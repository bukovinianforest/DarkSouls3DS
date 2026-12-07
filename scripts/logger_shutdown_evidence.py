"""Read-only DLGS v1/v2 decoder. v2 requires a fresh run nonce and receiver receipt.

Missing/invalid/unbound evidence is UNKNOWN, never replaced with a trailer.
File close success is not fsync or power-loss durability.
"""
from pathlib import Path
import struct

SIZE = 276
SIZE_V2 = 292
TITLE = 0x000400000D53D300
NAMES = ("magic", "version", "size", "flags", "join_result", "timeouts", "timeout_ms", "shed_after_ms",
         "elapsed_us", "fs_operation_plus_one", "fs_age_us", "close_bits", "remaining_queue", "dropped",
         "critical_dropped", "rejected", "discarded", "shed_records", "write_failures", "open_failures",
         "written", "truncated", "buffered_bytes", "storage_retained", "queued_records", "capacity",
         "queue_peak", "flush_in_progress")


def decode_report(data: bytes, expected_log_path: str | None, expected_run_id: str | None = None) -> dict:
    unknown = {"status": "UNKNOWN", "reason": "invalid_or_unbound_return_record",
               "power_loss_durability": "UNKNOWN", "validation": "REJECTED"}
    if len(data) not in (SIZE, SIZE_V2):
        return unknown
    if not expected_log_path:
        return {**unknown, "validation": "UNBOUND"}
    checksum = 2166136261
    for byte in data[:-4]:
        checksum = ((checksum ^ byte) * 16777619) & 0xffffffff
    if checksum != struct.unpack_from("<I", data, len(data) - 4)[0]:
        return unknown
    values = dict(zip(NAMES, struct.unpack_from("<28I", data)))
    version = 1 if len(data) == SIZE else 2
    if (values["magic"], values["version"], values["size"]) != (0x53474c44, version, len(data)):
        return unknown
    run_id = None
    if version == 2:
        run_id = data[272:288].hex()
        if not expected_run_id:
            return {**unknown, "validation": "UNBOUND", "reason": "missing_fresh_run_identity"}
        if not valid_run_id(expected_run_id) or run_id == "0"*32 or run_id != expected_run_id.lower():
            return {**unknown, "reason": "wrong_run_identity"}
    path = data[112:272]
    if b"\0" not in path:
        return unknown
    try:
        actual_path = path.split(b"\0", 1)[0].decode("utf-8", errors="strict")
    except UnicodeError:
        return unknown
    if path[len(actual_path.encode("utf-8")):] != bytes(160-len(actual_path.encode("utf-8"))):
        return unknown
    if actual_path != expected_log_path or values["flags"] & ~31 or values["close_bits"] & ~31:
        return unknown
    if values["fs_operation_plus_one"] > 4 or any(values[n] > 1 for n in ("storage_retained", "flush_in_progress")):
        return unknown
    if (values["remaining_queue"] > values["capacity"] or values["queue_peak"] > values["capacity"] or
            values["critical_dropped"] > values["dropped"]):
        return unknown
    flags = values["flags"]
    values.update(log_path=actual_path, run_id=run_id,
                  validation="ACCEPTED" if version == 2 else "LEGACY_PATH_ONLY", attempted=bool(flags & 1), joined=bool(flags & 2),
                  complete_claim=bool(flags & 4), finalized_claim=bool(flags & 8), shed=bool(flags & 16),
                  input_closed=bool(values["close_bits"] & 1), drained=bool(values["close_bits"] & 2),
                  trailer_submitted=bool(values["close_bits"] & 4), closed=bool(values["close_bits"] & 8),
                  close_failed=bool(values["close_bits"] & 16),
                  fs_operation=values["fs_operation_plus_one"] - 1, power_loss_durability="UNKNOWN")
    values["known_lost_records"] = sum(values[n] for n in ("dropped", "rejected", "discarded", "shed_records"))
    finalized = (values["attempted"] and values["joined"] and values["join_result"] == 0 and
                 values["close_bits"] == 15 and not any(values[n] for n in
                 ("remaining_queue", "buffered_bytes", "storage_retained", "flush_in_progress")) and
                 values["fs_operation"] == -1)
    complete = finalized and not any(values[n] for n in
                                    ("known_lost_records", "truncated", "open_failures", "write_failures"))
    reasons = []
    for condition, reason in (
        (not values["joined"], "worker_not_joined"), (values["join_result"] != 0, "join_returned_error_or_timeout"),
        (not values["drained"], "queue_not_drained"), (not values["trailer_submitted"], "trailer_not_submitted"),
        (not values["closed"], "sinks_not_closed"), (values["close_failed"], "sink_close_failed"),
        (values["remaining_queue"] != 0, "queue_bytes_remain"), (values["buffered_bytes"] != 0, "sink_bytes_remain"),
        (values["fs_operation"] >= 0, "filesystem_operation_outstanding"), (values["flush_in_progress"], "flush_outstanding"),
        (values["known_lost_records"] != 0, "reported_record_loss"), (values["truncated"] != 0, "records_truncated"),
        (values["open_failures"] != 0 or values["write_failures"] != 0, "filesystem_failures")):
        if condition:
            reasons.append(reason)
    values["incomplete_reasons"] = reasons
    values["lost_records_exact"] = finalized and not (values["open_failures"] or values["write_failures"])
    if values["complete_claim"] != complete or values["finalized_claim"] != finalized:
        return {**values, "status": "UNKNOWN", "validation": "REJECTED", "reason": "contradictory_return_record"}
    if not values["attempted"]:
        return {**values, "status": "UNKNOWN", "reason": "writer_stop_not_attempted"}
    return {**values, "status": "COMPLETE" if complete else "INCOMPLETE",
            "reason": "post_join_snapshot" if complete else "shutdown_did_not_certify_lossless_completion"}


def classify_evidence(log: dict, report_data: bytes | None, expected_log_path: str | None,
                      gameplay_status: str = "UNKNOWN", expected_run_id: str | None = None,
                      receipt_data: bytes | None = None) -> dict:
    shutdown = ({"status": "UNKNOWN", "reason": "no_independent_return_record", "power_loss_durability": "UNKNOWN"}
                if report_data is None else decode_report(report_data, expected_log_path, expected_run_id))
    receipt = decode_receipt(receipt_data, report_data, expected_run_id)
    diagnostics = shutdown["status"]
    if diagnostics == "COMPLETE" and (shutdown.get("validation") != "ACCEPTED" or receipt["status"] != "RECEIVED"):
        diagnostics = "UNKNOWN"
    if log["status"] != "PASS" or not log.get("no_reported_loss", False):
        diagnostics = "INCOMPLETE"
    if diagnostics == "COMPLETE":
        # A genuine post-close result cannot reconcile a truncated or different
        # collected file. Compare every trailer counter represented in both.
        trailer = log["trailer_counters"]
        aliases = {"bulk_shed": "shed_records", "capacity": "capacity", "queue_peak": "queue_peak"}
        for key in ("written", "dropped", "rejected", "discarded", "write_failures", "open_failures",
                    "critical_dropped", "bulk_shed", "capacity", "queue_peak"):
            if trailer[key] != shutdown[aliases.get(key, key)]:
                diagnostics = "INCOMPLETE"
                shutdown["collection_reason"] = "trailer_and_post_close_record_disagree"
                break
    if gameplay_status == "FAILED":
        acceptance = "GAMEPLAY_FAILED"
    elif gameplay_status == "PASS" and diagnostics == "COMPLETE":
        acceptance = "GAMEPLAY_PASS_DIAGNOSTICS_COMPLETE"
    elif gameplay_status == "PASS" and diagnostics == "INCOMPLETE":
        acceptance = "GAMEPLAY_PASS_DIAGNOSTICS_INCOMPLETE"
    else:
        acceptance = "EVIDENCE_UNKNOWN"
    return {"gameplay": gameplay_status, "diagnostics": diagnostics, "acceptance": acceptance, "shutdown": shutdown, "receipt": receipt}


def valid_run_id(text: str) -> bool:
    return isinstance(text, str) and len(text) == 32 and any(c != "0" for c in text) and all(c in "0123456789abcdefABCDEF" for c in text)


def checksum(data: bytes) -> int:
    value = 2166136261
    for byte in data:
        value = ((value ^ byte) * 16777619) & 0xffffffff
    return value


def decode_receipt(data: bytes | None, packet: bytes | None, expected_run_id: str | None) -> dict:
    unknown = {"status": "UNKNOWN", "validation": "MISSING" if data is None else "REJECTED",
               "power_loss_durability": "UNKNOWN"}
    if data is None or packet is None or len(data) != 44 or len(packet) != SIZE_V2 or not valid_run_id(expected_run_id):
        return unknown
    magic, version, length, sender = struct.unpack_from("<IIIQ", data)
    if (magic, version, length, sender) != (0x52474c44, 1, 44, TITLE):
        return unknown
    if struct.unpack_from("<I", packet, 288)[0] != checksum(packet[:288]):
        return unknown
    if (data[20:36].hex() != expected_run_id.lower() or data[20:36] != packet[272:288] or
            struct.unpack_from("<I", data, 36)[0] != struct.unpack_from("<I", packet, 288)[0] or
            struct.unpack_from("<I", data, 40)[0] != checksum(data[:40])):
        return unknown
    return {"status": "RECEIVED", "validation": "ACCEPTED", "sender": f"{sender:016X}",
            "run_id": expected_run_id.lower(), "packet_received_in_RAM": True, "agent_SD_written": False,
            "transport": "APT_ReceiveDeliverArg+GET", "power_loss_durability": "UNKNOWN"}
