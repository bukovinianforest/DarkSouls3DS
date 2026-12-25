#pragma once
#include "../scene/scene.h"

namespace ds {
// The file loader validates metadata once; this also validates a submitted DrawItem before the
// renderer turns its byte offsets into GPU addresses. No index scan or allocation in the frame.
inline bool validSceneDraw(const SceneData& s,const DrawItem& item,uint32_t run_triangles) {
    if(!s.batches || !s.chunks || !s.cells || !s.materials ||
       item.batch>=s.batch_count || item.chunk>=s.chunk_count)return false;
    const auto& b=s.batches[item.batch];const auto& ch=s.chunks[item.chunk];
    if(item.runs && (!run_triangles || uint64_t(item.first)*run_triangles*3>=b.index_count))return false;
    if(b.material>=s.material_count || ch.cell>=s.cell_count || b.lod>1 ||
       b.vertex_format>=dsf::kVfCount || !b.vertex_count || b.vertex_count>65535 ||
       !b.index_count || b.index_count%3 || (b.vertex_offset&15u) || (b.index_offset&3u))return false;
    const uint32_t first=b.lod ? ch.lod1_first_batch : ch.first_batch;
    const uint32_t count=b.lod ? ch.lod1_batch_count : ch.batch_count;
    if(item.batch<first || uint64_t(item.batch)>=uint64_t(first)+count)return false;
    const auto& cell=s.cells[ch.cell];
    const auto size=cell.blob_size[b.lod];
    if(cell.vertex_bytes[b.lod]>size || b.index_offset<cell.vertex_bytes[b.lod])return false;
    return uint64_t(b.vertex_offset)+uint64_t(b.vertex_count)*dsf::kVertexStride[b.vertex_format]<=cell.vertex_bytes[b.lod] &&
           uint64_t(b.index_offset)+uint64_t(b.index_count)*2<=size;
}
} // namespace ds
