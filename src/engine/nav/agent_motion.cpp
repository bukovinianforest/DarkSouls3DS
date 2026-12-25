#include "agent_motion.h"

#include <cmath>
#include <initializer_list>

#include "../core/finite.h"

namespace ds {

const char* navLocateString(NavLocate l) {
    switch (l) {
        case NavLocate::None: return "none";
        case NavLocate::Below: return "below";
        case NavLocate::Nearest: return "nearest";
    }
    return "?";
}

const char* navMoveResultString(NavMoveResult r) {
    switch (r) {
        case NavMoveResult::Moved: return "moved";
        case NavMoveResult::Reached: return "reached";
        case NavMoveResult::Blocked: return "blocked";
        case NavMoveResult::Separated: return "separated";
        case NavMoveResult::OffMesh: return "off-mesh";
        case NavMoveResult::Falls: return "falls";
        case NavMoveResult::Invalid: return "invalid";
    }
    return "?";
}

NavLocate locateOnNavmesh(const NavMesh& mesh, const Vec3& p, float max_up, float max_down, float fallback_radius,
                          const NavFilter& f, NavLocateResult* out) {
    NavLocateResult r;
    if (mesh.projectPoint(p, max_up, max_down, f, &r.point)) {
        r.how = NavLocate::Below;
        r.tested = mesh.lastPolysTested();
    } else {
        r.tested = mesh.lastPolysTested();
        if (fallback_radius > 0 && mesh.nearestPoly(p, fallback_radius, f, &r.point)) r.how = NavLocate::Nearest;
        if (fallback_radius > 0) r.tested += mesh.lastPolysTested();
    }
    if (r.how != NavLocate::None) r.distance = length(r.point.pos - p);
    else r.point = NavPoint();
    if (out) *out = r;
    return r.how;
}

namespace {

// On the navmesh: a polygon straight below or above (nav_up / nav_down), or one within nav_slack in
// XZ (string-pulled corners lie on edges; the floor can be 0.6 m above the navmesh, so a 3D radius
// alone would not do).
bool onNavmesh(const NavMesh& mesh, const Vec3& p, const NavFilter& f, const NavAgentSettings& s, NavPoint* at) {
    if (mesh.projectPoint(p, s.nav_up, s.nav_down, f, at)) return true;
    if (!(s.nav_slack > 0) || !mesh.nearestPoly(p, s.nav_slack + 0.6f, f, at)) return false;
    const float dx = at->pos.x - p.x, dz = at->pos.z - p.z;
    return dx * dx + dz * dz <= s.nav_slack * s.nav_slack;
}

// On the line of the path segment being walked (within nav_slack in XZ), both of its ends on the
// navmesh, and within nav_gap of a polygon in XZ. The NVM links some polygons that share no edge and
// the string-pulled path crosses the gap (console run 60: 0.1 m between polygons 1682 and 1600; of
// 2000 random walking paths 13 stopped off-mesh without this, 2 with it). Not further: the blocking
// sweep sees only its first contact, and walking into a wall's end it can slide past the side face.
bool onPathLine(const NavMesh& mesh, const NavPath& path, uint32_t w, const Vec3& p, const NavFilter& f,
                const NavAgentSettings& s) {
    if (!(s.nav_gap > 0)) return false;
    const Vec3& a = path.points[w - 1];
    const Vec3& b = path.points[w];
    const float sx = b.x - a.x, sz = b.z - a.z, len2 = sx * sx + sz * sz;
    float u = len2 > 1e-8f ? ((p.x - a.x) * sx + (p.z - a.z) * sz) / len2 : 0.0f;
    u = u < 0 ? 0 : (u > 1 ? 1 : u);
    const float lx = a.x + sx * u - p.x, lz = a.z + sz * u - p.z;
    NavPoint near;
    if (lx * lx + lz * lz > s.nav_slack * s.nav_slack || !mesh.nearestPoly(p, s.nav_gap + 0.6f, f, &near)) return false;
    const float dx = near.pos.x - p.x, dz = near.pos.z - p.z;
    return dx * dx + dz * dz <= s.nav_gap * s.nav_gap && onNavmesh(mesh, a, f, s, &near) && onNavmesh(mesh, b, f, s, &near);
}

// The step `disp` pushed out of the bodies, sliding round them (as CharacterController::move does
// for the player). A body straight ahead is passed on the side `side` (+1 right, -1 left, 0 straight
// out), so two agents walking into each other both turn right instead of pushing back and forth.
// The result is limited to one step, so an overlap resolves over a few frames.
Vec3 pushOut(const Vec3& feet, Vec3 disp, const Vec3& dir, float step, const NavAgentBody* bodies, int body_count,
             const NavAgentSettings& s, float side, float* hardest, int32_t* by, bool* ahead) {
    const Vec3 right(-dir.z, 0, dir.x);
    for (int i = 0; bodies && i < body_count; i++) {
        const NavAgentBody& b = bodies[i];
        if (!isFinite(b.feet) || !(b.radius > 0) || !(b.height > 0)) continue;
        const Vec3 p = feet + disp;
        if (p.y >= b.feet.y + b.height || b.feet.y >= p.y + s.height) continue;
        const Vec3 off(p.x - b.feet.x, 0.0f, p.z - b.feet.z);
        const float reach = b.radius + s.radius;
        if (!(length(off) < reach)) continue;
        Vec3 out = off;
        if (step > 1e-6f && dot(off, dir) < 0 && std::fabs(dot(off, right)) < 0.3f * reach) {
            *ahead = true;
            out += right * (0.5f * reach * side);
        }
        const float olen = length(out);
        const Vec3 push = olen > 1e-4f ? out * (reach / olen) - off : Vec3(reach, 0, 0);  // on its axis: +X
        disp += push;
        const float amount = length(push);
        if (amount > *hardest) {
            *hardest = amount;
            *by = b.id;
        }
    }
    const float limit = std::fmax(step, 0.05f);
    const float hlen = std::sqrt(disp.x * disp.x + disp.z * disp.z);
    return hlen > limit ? Vec3(disp.x * (limit / hlen), 0, disp.z * (limit / hlen)) : Vec3(disp.x, 0, disp.z);
}

// One horizontal displacement checked: blocking, floor height, navmesh (a step across a navmesh edge
// is replaced once by a step to the closest navmesh point). Moved (o->feet, poly, moved, on_ground), Blocked (o->block) or OffMesh; o is
// left as it was unless Moved or Blocked.
NavMoveResult tryMove(const NavMesh& mesh, const CollisionQuery& collision, const NavPath& path, uint32_t w,
                      const Vec3& feet, const Vec3& disp, float dxz, const NavFilter& f, const NavAgentSettings& s,
                      bool slide, NavMoveOutput* o) {
    const float hlen = std::sqrt(disp.x * disp.x + disp.z * disp.z);
    if (hlen < 1e-5f) {
        o->feet = feet;
        o->moved = 0;
        return NavMoveResult::Moved;
    }
    // Blocking: a thin capsule standing a step height above the feet, so risers and kerbs the navmesh
    // walks over do not count; only a head-on contact blocks (grazing a wall at a corner does not: the
    // navmesh keeps the agent off walls), also one the capsule already touches (an agent that slid
    // along the navmesh edge up to a wall).
    // Over a ledge the feet stay on its floor, above the path, until that floor ends.
    const bool drop = s.falls && (path.segments[w - 1].type == NavTransition::Drop ||
                                  (w > 1 && path.segments[w - 2].type == NavTransition::Drop));
    const bool walk = drop || path.segments[w - 1].type == NavTransition::Walk;
    if (walk) {
        const Vec3 mdir(disp.x / hlen, 0, disp.z / hlen);
        const Vec3 a = feet + Vec3(0, s.step_height + s.probe_radius, 0);
        const Vec3 b = feet + Vec3(0, std::fmax(s.step_height + s.probe_radius, s.height - s.probe_radius), 0);
        CollisionHit hit;
        struct Blocking { Vec3 direction; float head_on; } blocking{mdir,s.head_on};
        CollisionFilter filter;
        filter.user = &blocking;
        filter.accept_sweep_contact = [](const Vec3&, const Vec3& normal, const Vec3& face, void* user) {
            const auto& b = *static_cast<const Blocking*>(user);
            // A tread/slope edge can return a horizontal contact normal even though its FACE is
            // not a blocking wall. Likewise, touching the end of a wall parallel to the path
            // must not turn a grazing edge into a frontal plane (stair/doorway traversal).
            if (std::fabs(face.y)>=0.3f) return false;
            return normal.y<0.3f && dot(normal,b.direction)<-b.head_on &&
                   std::fabs(dot(face,b.direction))>b.head_on;
        };
        if (dxz>s.block_skip && collision.sweepCapsule(a, b, s.probe_radius, disp, filter, &hit)) {
            o->block = hit;
            return NavMoveResult::Blocked;
        }
        // Clearance deliberately permits grazing edges. It must not permit an actual wall
        // crossing on a diagonal (outside the head-on cone). Validate the swept body axis at
        // bottom, middle and top; rays test finite, vertical wall faces (1e-4 normal Y
        // allows quantization noise). Inclined tread/edge faces keep the existing stair policy.
        // Distance0 cannot identify which side an embedded/spawned agent came from; the
        // capsule handles inward contact, while the axis check must allow leaving the face.
        CollisionFilter walls;walls.non_walkable_only=true;
        for(float y : {s.step_height+s.probe_radius, (s.step_height+s.height)*0.5f,
                        s.height-s.probe_radius}) {
            if(collision.raycast(feet+Vec3(0,y,0),mdir,hlen,walls,&hit) && hit.distance>0 &&
               std::fabs(hit.normal.y)<1e-4f && dot(hit.normal,mdir)<-1e-5f) {
                o->block=hit;return NavMoveResult::Blocked;
            }
        }
    }
    // Height: on walking segments the collision floor, probed from the current feet (the navmesh can
    // lie well below the floor, and a straight path between two waypoints at different heights far
    // from it). Ladders and drops, and a walk with no floor found, follow the path height.
    Vec3 np(feet.x + disp.x, feet.y, feet.z + disp.z);
    GroundHit g;
    bool on_ground = false;
    const float down = drop ? s.step_height : s.ground_down;
    if (walk && (collision.groundQuery(np, s.ground_up, down, 0.0f, &g) ||
                 (s.ground_radius > 0 && collision.groundQuery(np, s.ground_up, down, s.ground_radius, &g)))) {
        np.y = g.height;
        on_ground = true;
    } else {
        const Vec3& target = path.points[w];
        const Vec3& prev = path.points[w - 1];
        const float sx = target.x - prev.x, sz = target.z - prev.z, seg2 = sx * sx + sz * sz;
        float u = seg2 > 1e-8f ? ((np.x - prev.x) * sx + (np.z - prev.z) * sz) / seg2 : 1.0f;
        u = u < 0 ? 0 : (u > 1 ? 1 : u);
        np.y = prev.y + (target.y - prev.y) * u;
    }
    if (drop) {
        const bool falls = !on_ground && np.y < feet.y - s.step_height;
        if (falls) np.y = feet.y;
        if (falls || np.y > path.points[w].y + s.nav_down) {  // the navmesh here is the one below
            o->feet = np;
            o->poly = -1;
            o->moved = hlen;
            o->on_ground = on_ground;
            return falls ? NavMoveResult::Falls : NavMoveResult::Moved;
        }
    }
    // Never off the navmesh, unless the agent already is (spawned or pushed off it): then any step is
    // allowed, the path leads back. An agent pushed off the line of its path may find that line
    // crossing the navmesh edge: it steps to the closest navmesh point instead (sliding along the edge).
    NavPoint at, here;
    if (!onNavmesh(mesh, np, f, s, &at)) {
        at = NavPoint();
        if (!onPathLine(mesh, path, w, np, f, s) &&
            (onNavmesh(mesh, feet, f, s, &here) || onPathLine(mesh, path, w, feet, f, s))) {
            NavPoint edge;
            if (slide && mesh.nearestPoly(np, s.nav_slack + 0.6f + hlen, f, &edge)) {
                const Vec3 along(edge.pos.x - feet.x, 0, edge.pos.z - feet.z);
                if (dot(along, disp) > 1e-6f) return tryMove(mesh, collision, path, w, feet, along, dxz, f, s, false, o);
            }
            return NavMoveResult::OffMesh;
        }
    }
    o->feet = np;
    o->poly = at.poly;
    o->moved = hlen;
    o->on_ground = on_ground;
    return NavMoveResult::Moved;
}

}  // namespace

uint32_t nextPathWaypoint(const NavPath& path,uint32_t waypoint,const Vec3& feet,float arrive) {
    if(path.point_count>NavPath::kMaxPoints)return path.point_count;
    uint32_t w=waypoint<1?1:waypoint;
    while(w<path.point_count) {
        const float near=w+1==path.point_count?std::fmax(arrive,1e-3f):1e-3f;
        const float dx=path.points[w].x-feet.x,dz=path.points[w].z-feet.z;
        if(dx*dx+dz*dz>near*near)break;
        ++w;
    }
    return w;
}

bool stepAlongPath(const NavMesh& mesh, const CollisionQuery& collision, const NavPath& path, uint32_t waypoint,
                   const Vec3& feet, float speed, float dt, const NavFilter& f, const NavAgentBody* bodies,
                   int body_count, const NavAgentSettings& s, NavMoveOutput* out) {
    if (!out) return false;
    NavMoveOutput o;
    o.feet = feet;
    o.waypoint = waypoint;
    if (!mesh.valid() || !collision.valid() || !isFinite(feet) || !isFinite(dt) || !(dt > 0) || !(speed >= 0) || !isFinite(speed) ||
        path.point_count == 0 || path.point_count > NavPath::kMaxPoints || !(s.height > s.step_height)) {
        *out = o;
        return false;
    }
    // points[0] is where the path started; skip the waypoints already reached. Corners are walked to
    // exactly (each step stops on the waypoint): turning early would cut the corner off the navmesh.
    const uint32_t w = nextPathWaypoint(path,waypoint,feet,s.arrive);
    o.waypoint = w;
    if (w >= path.point_count) {
        o.result = NavMoveResult::Reached;
        *out = o;
        return true;
    }
    const float tx = path.points[w].x - feet.x, tz = path.points[w].z - feet.z;
    const float dxz = std::sqrt(tx * tx + tz * tz);
    const Vec3 dir(tx / dxz, 0, tz / dxz);
    o.yaw = std::atan2(dir.x, dir.z);
    const float step = std::fmin(dxz, speed * dt);

    float hardest = 0;
    bool ahead = false;
    Vec3 disp = pushOut(feet, dir * step, dir, step, bodies, body_count, s, 1.0f, &hardest, &o.separated_by, &ahead);
    NavMoveResult r = tryMove(mesh, collision, path, w, feet, disp, dxz, f, s, true, &o);
    if (r == NavMoveResult::Blocked && s.along_walls && hardest <= 0) {
        // The way touches a leaning rock or a trunk: along its face, to the side that leads on. Straight before it neither does:
        // then to the side where the way is free a little further.
        const float nl = std::sqrt(o.block.normal.x * o.block.normal.x + o.block.normal.z * o.block.normal.z);
        Vec3 along = nl > 1e-3f ? Vec3(-o.block.normal.z / nl, 0, o.block.normal.x / nl) : Vec3(0, 0, 0);
        if (dot(along, dir) < 0) along = along * -1.0f;
        NavMoveOutput slid = o;
        const auto walks = [&](const Vec3& from, const Vec3& by) {
            return tryMove(mesh, collision, path, w, from, by, dxz, f, s, true, &slid) == NavMoveResult::Moved;
        };
        bool found = nl > 1e-3f && dot(along, dir) > 0.15f;
        for (float aside : {0.6f, 1.0f}) {
            for (float sign : {1.0f, -1.0f}) {
                const Vec3 way = along * sign;
                if (found || nl <= 1e-3f || !walks(feet, way * aside)) continue;
                const Vec3 there = slid.feet;
                if (walks(there, dir * 0.3f)) { along = way; found = true; }
            }
        }
        if (found && walks(feet, along * step) && slid.moved > 0.3f * step) {
            o = slid;
            r = NavMoveResult::Moved;
        }
    }
    if (r != NavMoveResult::Moved && r != NavMoveResult::Falls && hardest > 0) {
        // Pushed into a wall or off the navmesh: round a body ahead on the left, then straight out of
        // the bodies; if neither works the bodies hold it where it is.
        for (float side : {-1.0f, 0.0f}) {
            if (!ahead) break;
            float h = 0;
            int32_t by = -1;
            bool a = false;
            disp = pushOut(feet, dir * step, dir, step, bodies, body_count, s, side, &h, &by, &a);
            r = tryMove(mesh, collision, path, w, feet, disp, dxz, f, s, true, &o);
            if (r == NavMoveResult::Moved) break;
        }
        if (r != NavMoveResult::Moved) {
            o.feet = feet;
            o.result = NavMoveResult::Separated;
            *out = o;
            return true;
        }
    }
    if (r == NavMoveResult::Moved && hardest > 0 && disp.x * dir.x + disp.z * dir.z < s.push_blocked * step)
        r = NavMoveResult::Separated;
    o.result = r;
    *out = o;
    return true;
}

}  // namespace ds
