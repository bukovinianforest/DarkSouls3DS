#pragma once
#ifndef DS3DS_WRITER_STOP_WIRE_V2_H
#define DS3DS_WRITER_STOP_WIRE_V2_H
// DLGS v2 adds a fresh host challenge to the unchanged v1 status/path fields.
// Shared verbatim with the separately reviewed console-agent receiver patch.
// C99/C++17, byte access only; no allocation, SDK, filesystem or packed ABI.
#include <stdint.h>
#include <stddef.h>
#include <string.h>
#define DLGS_V1_BYTES 276u
#define DLGS_V2_BYTES 292u
#define DLGS_PATH_OFFSET 112u
#define DLGS_PATH_BYTES 160u
#define DLGS_NONCE_OFFSET 272u
#define DLGS_NONCE_BYTES 16u
#define DLGS_TITLE UINT64_C(0x000400000D53D300)
static inline uint32_t dlgs_word(const uint8_t* p) {
    return (uint32_t)p[0]|((uint32_t)p[1]<<8)|((uint32_t)p[2]<<16)|((uint32_t)p[3]<<24);
}
static inline uint32_t dlgs_checksum(const uint8_t* p,size_t n) {
    uint32_t h=2166136261u;size_t i;for(i=0;i<n;++i)h=(h^p[i])*16777619u;return h;
}
static inline int dlgs_nonce_present(const uint8_t* nonce) {
    unsigned value=0;size_t i;for(i=0;i<DLGS_NONCE_BYTES;++i)value|=nonce[i];return value!=0;
}
static inline int dlgs_parse_nonce(const char* text,uint8_t* nonce) {
    uint8_t decoded[DLGS_NONCE_BYTES];size_t i;
    if(!text || !nonce || strlen(text)!=DLGS_NONCE_BYTES*2)return 0;
    for(i=0;i<DLGS_NONCE_BYTES*2;++i) {
        unsigned char ch=(unsigned char)text[i];unsigned v;
        if(ch>='0' && ch<='9')v=ch-'0';else if(ch>='a' && ch<='f')v=ch-'a'+10;
        else if(ch>='A' && ch<='F')v=ch-'A'+10;else return 0;
        if(!(i&1))decoded[i/2]=(uint8_t)(v<<4);else decoded[i/2]|=(uint8_t)v;
    }
    if(!dlgs_nonce_present(decoded))return 0;
    memcpy(nonce,decoded,sizeof(decoded));return 1;
}
static inline int dlgs_path_valid(const uint8_t* path) {
    static const char root[]="sdmc:/3ds/n64to3ds-agent/DarkSouls3DS/luna/runs/";
    static const char suffix[]="/ds3ds.log";
    size_t n=0,i;
    while(n<DLGS_PATH_BYTES && path[n]) {
        if(path[n]<0x21 || path[n]>0x7e || path[n]=='\\')return 0;
        ++n;
    }
    if(n==DLGS_PATH_BYTES || n<=sizeof(root)-1+sizeof(suffix)-1)return 0;
    if(memcmp(path,root,sizeof(root)-1) || memcmp(path+n-(sizeof(suffix)-1),suffix,sizeof(suffix)-1))return 0;
    for(i=0;i+1<n;++i)if((path[i]=='.' && path[i+1]=='.') || (path[i]=='/' && path[i+1]=='/'))return 0;
    for(i=n;i<DLGS_PATH_BYTES;++i)if(path[i])return 0;
    return 1;
}
// Framing gate only; host binds the nonce/path to its immutable run metadata.
// APT sender is checked separately. No SD access or application mutex here.
static inline int dlgs_report_valid(const uint8_t* p,size_t size) {
    if(!p || size!=DLGS_V2_BYTES || dlgs_word(p)!=0x53474c44u ||
       dlgs_word(p+4)!=2 || dlgs_word(p+8)!=DLGS_V2_BYTES)return 0;
    if(dlgs_word(p+size-4)!=dlgs_checksum(p,size-4) || (dlgs_word(p+12)&~31u) ||
       (dlgs_word(p+44)&~31u) || dlgs_word(p+36)>4 || dlgs_word(p+92)>1 || dlgs_word(p+108)>1)return 0;
    return dlgs_path_valid(p+DLGS_PATH_OFFSET) && dlgs_nonce_present(p+DLGS_NONCE_OFFSET);
}

#endif // DS3DS_WRITER_STOP_WIRE_V2_H
