#pragma once

#include "async_writer_3ds.h"
#include "writer_stop_wire.h"
#include <cstring>

namespace ds {
// Independent RAM return record for aptSetChainloaderArgs (limit 0x300 B).
// Versioned little-endian words + NUL-terminated log path + FNV-1a checksum.
// No allocations, filesystem calls, waits or dependency on the log trailer.
// Submission is NOT receipt: a runner without receiver support reports UNKNOWN.
constexpr size_t kWriterStopReportWords=28, kWriterStopReportPath=160;
constexpr size_t kWriterStopReportBytes=kWriterStopReportWords*4+kWriterStopReportPath+4;
static_assert(kWriterStopReportBytes<=0x300,"APT deliver argument limit");
inline uint32_t writerStopChecksum(const uint8_t* bytes,size_t size) {
    uint32_t hash=2166136261u;
    for(size_t i=0;i<size;++i)hash=(hash^bytes[i])*16777619u;
    return hash;
}
inline bool writerStopReport(const WriterStopStatus& s,const char* log_path,
                             uint8_t* bytes,size_t capacity) {
    if(!bytes || capacity<kWriterStopReportBytes || !log_path ||
       strnlen(log_path,kWriterStopReportPath)>=kWriterStopReportPath)return false;
    std::memset(bytes,0,kWriterStopReportBytes);
    const auto put=[&](size_t word,uint32_t value) {
        for(unsigned b=0;b<4;++b)bytes[word*4+b]=uint8_t(value>>(8*b));
    };
    const auto& c=s.counters;
    const uint32_t flags=unsigned(s.attempted)|(unsigned(s.joined)<<1)|
        (unsigned(s.complete)<<2)|(unsigned(s.finalized)<<3)|(unsigned(s.shed)<<4);
    const uint32_t close=unsigned(s.close.input_closed)|(unsigned(s.close.queue_drained)<<1)|
        (unsigned(s.close.trailer_submitted)<<2)|(unsigned(s.close.streams_closed)<<3)|
        (unsigned(s.close.close_failed)<<4);
    const auto micros=[](float ms) {return ms<=0 ? 0u : ms>=4294967.0f ? UINT32_MAX : uint32_t(ms*1000.0f);};
    const uint32_t words[kWriterStopReportWords]={0x53474c44u,1,kWriterStopReportBytes,flags,
        uint32_t(s.join_result),s.timeouts,s.timeout_ms,s.shed_after_ms,micros(s.elapsed_ms),
        uint32_t(s.fs_operation+1),micros(s.fs_call_age_ms),close,c.queued_bytes,c.records_dropped,
        c.critical_dropped,c.records_rejected,c.records_discarded,c.records_shed,c.write_failures,
        c.open_failures,c.records_written,c.truncated,s.buffered_bytes,unsigned(s.storage_retained),
        c.records_queued,c.capacity,c.queue_high_water,unsigned(s.flush_in_progress)};
    for(size_t i=0;i<kWriterStopReportWords;++i)put(i,words[i]);
    std::memcpy(bytes+kWriterStopReportWords*4,log_path,std::strlen(log_path));
    put(kWriterStopReportBytes/4-1,writerStopChecksum(bytes,kWriterStopReportBytes-4));
    return true;
}
// v1 stays readable for archived evidence; v2 is required for fresh-run binding.
constexpr size_t kWriterStopReportV2Bytes=DLGS_V2_BYTES;
static_assert(kWriterStopReportV2Bytes<=0x300,"APT deliver argument limit");
inline bool writerStopReportV2(const WriterStopStatus& s,const char* log_path,
                              const uint8_t* run_id,uint8_t* bytes,size_t capacity) {
    if(!bytes || capacity<kWriterStopReportV2Bytes || !run_id || !dlgs_nonce_present(run_id))return false;
    if(!writerStopReport(s,log_path,bytes,capacity))return false;
    bytes[4]=2;bytes[8]=uint8_t(kWriterStopReportV2Bytes);bytes[9]=uint8_t(kWriterStopReportV2Bytes>>8);
    std::memcpy(bytes+DLGS_NONCE_OFFSET,run_id,DLGS_NONCE_BYTES);
    const auto checksum=writerStopChecksum(bytes,kWriterStopReportV2Bytes-4);
    for(unsigned b=0;b<4;++b)bytes[kWriterStopReportV2Bytes-4+b]=uint8_t(checksum>>(8*b));
    return true;
}
// One production submission path, exercised by the host integration harness.
// true means copied to libctru RAM; it never means received by another process.
inline bool writerStopSubmit(const WriterStopStatus& status,const char* log_path,
                             const char* run_id_text,uint64_t target) {
    if(!target)return false;
    uint8_t report[kWriterStopReportV2Bytes],run_id[DLGS_NONCE_BYTES];
    const bool bound=dlgs_parse_nonce(run_id_text,run_id)!=0;
    const size_t bytes=bound ? kWriterStopReportV2Bytes : kWriterStopReportBytes;
    const bool encoded=bound ? writerStopReportV2(status,log_path,run_id,report,sizeof(report)) :
        writerStopReport(status,log_path,report,sizeof(report));
    if(!encoded)return false;
    // Includes partial initialization before GameApp's earlier target setup.
    aptSetChainloader(target,MEDIATYPE_SD);
    aptSetChainloaderArgs(report,bytes,nullptr);
    return true;
}
} // namespace ds
