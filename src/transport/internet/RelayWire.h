#pragma once
#include <array>
#include <cstdint>
#include <string>
#include <string_view>
#include <optional>
#include <vector>
#include <span>
#include <algorithm>

namespace ec::relaywire {
using Bytes = std::vector<std::uint8_t>;
using PacketId = std::array<std::uint8_t,16>;
using Nonce = std::array<std::uint8_t,32>;
enum class Op : std::uint8_t { Send=1, Deliver=2, Ack=3 };
inline constexpr std::size_t HeaderSize=28, MaxPayload=2*1024*1024, MaxPeer=128;
struct Frame { Op op; std::string peer; PacketId packet; Bytes payload; };
// Reject overlong sequences, surrogates, invalid continuations and > U+10FFFF.
inline bool utf8(std::string_view s) {
    std::size_t i=0;
    while(i<s.size()) {
        auto a=static_cast<unsigned char>(s[i++]);
        if(a<0x80) continue;
        unsigned n=0, cp=0, min=0;
        if(a>=0xc2 && a<=0xdf) {n=1;cp=a&31;min=0x80;}
        else if(a>=0xe0 && a<=0xef) {n=2;cp=a&15;min=0x800;}
        else if(a>=0xf0 && a<=0xf4) {n=3;cp=a&7;min=0x10000;}
        else return false;
        if(n>s.size()-i) return false;
        while(n--) {auto b=static_cast<unsigned char>(s[i++]);if((b&0xc0)!=0x80)return false;cp=(cp<<6)|(b&63);}
        if(cp<min || cp>0x10ffff || (cp>=0xd800 && cp<=0xdfff))return false;
    }
    return true;
}
inline bool valid(const Frame &f) {
    if(f.peer.size()>MaxPeer || f.payload.size()>MaxPayload || !utf8(f.peer)) return false;
    switch(f.op) {
    case Op::Ack:return f.peer.empty() && f.payload.empty();
    case Op::Send: case Op::Deliver:return !f.peer.empty();
    }
    return false;
}
inline void appendBE(Bytes &b,std::uint32_t x,unsigned n) {
    while(n) {--n;b.push_back(static_cast<std::uint8_t>(x>>(8*n)));}
}
inline std::optional<Bytes> encode(const Frame &f) {
    if(!valid(f)) return std::nullopt;
    Bytes b{'E','C','R','1',static_cast<std::uint8_t>(f.op),0};
    appendBE(b,static_cast<std::uint32_t>(f.peer.size()),2);
    b.insert(b.end(),f.packet.begin(),f.packet.end());
    appendBE(b,static_cast<std::uint32_t>(f.payload.size()),4);
    b.insert(b.end(),f.peer.begin(),f.peer.end());b.insert(b.end(),f.payload.begin(),f.payload.end());
    return b;
}
inline std::optional<Frame> decode(std::span<const std::uint8_t> b) {
    if(b.size()<HeaderSize || b[0]!='E'||b[1]!='C'||b[2]!='R'||b[3]!='1'||b[5]!=0) return std::nullopt;
    if(b[4]<1||b[4]>3) return std::nullopt;
    std::size_t peer=(std::size_t(b[6])<<8)|b[7];
    std::uint32_t payload=0;for(unsigned i=24;i<28;++i)payload=(payload<<8)|b[i];
    if(peer>MaxPeer||payload>MaxPayload||b.size()!=HeaderSize+peer+payload) return std::nullopt;
    Frame f{static_cast<Op>(b[4]),std::string(reinterpret_cast<const char*>(b.data()+HeaderSize),peer),{}, {}};
    std::copy_n(b.begin()+8,16,f.packet.begin());
    f.payload.assign(b.begin()+HeaderSize+peer,b.end());
    if(!valid(f))return std::nullopt;
    return f;
}
// Exact DEV9 transcript; signing and secret storage remain future adapter concerns.
inline std::optional<Bytes> authTranscript(std::string_view peer,std::string_view kid,const Nonce &server,const Nonce &client) {
    if(peer.empty()||peer.size()>MaxPeer||!utf8(peer)||kid.empty()||kid.size()>64)return std::nullopt;
    for(char c:kid)if(!((c>='a'&&c<='z')||(c>='A'&&c<='Z')||(c>='0'&&c<='9')||c=='.'||c=='_'||c=='-'))return std::nullopt;
    constexpr std::string_view context="ECHAT-RELAY-AUTH-1";
    Bytes b(context.begin(),context.end());b.push_back(0);
    appendBE(b,static_cast<std::uint32_t>(peer.size()),2);b.insert(b.end(),peer.begin(),peer.end());
    b.push_back(static_cast<std::uint8_t>(kid.size()));b.insert(b.end(),kid.begin(),kid.end());
    b.insert(b.end(),server.begin(),server.end());b.insert(b.end(),client.begin(),client.end());return b;
}
}
