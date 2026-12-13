#include "transport/internet/RelayWire.h"
#include "RelayWireVectors.h"
#include <iostream>
#include <cstdlib>
using namespace ec::relaywire;
static void check(bool b,const char *why){if(!b){std::cerr<<why<<'\n';std::abort();}}
int main(){
    PacketId id{};for(unsigned i=0;i<16;++i)id[i]=i;
    const std::string peer="peer-\xe6\xb5\x8b\xe8\xaf\x95";
    Bytes payload{0,255,'o','p','a','q','u','e'};
    for(auto op:{Op::Send,Op::Deliver,Op::Ack}){
        Frame f{op,op==Op::Ack?"":peer,id,op==Op::Ack?Bytes{}:payload};
        const auto &v=op==Op::Send?sendVector:op==Op::Deliver?deliverVector:ackVector;
        check(encode(f)==v,"python encode vector");auto d=decode(v);
        check(d&&d->op==f.op&&d->peer==f.peer&&d->packet==f.packet&&d->payload==f.payload,"python decode vector");
        for(std::size_t n=0;n<v.size();++n)check(!decode(std::span(v).first(n)),"truncation");
        auto extra=v;extra.push_back(0);check(!decode(extra),"trailing bytes");
    }
    auto bad=sendVector;bad[5]=1;check(!decode(bad),"reserved");bad=sendVector;bad[4]=9;check(!decode(bad),"op");
    bad=sendVector;bad[28]=0xff;check(!decode(bad),"UTF8");bad=sendVector;bad[24]=0xff;check(!decode(bad),"size");
    check(!encode(Frame{Op::Ack,"x",id,{}}),"ack peer");check(!encode(Frame{Op::Ack,"",id,{1}}),"ack payload");
    check(!encode(Frame{Op::Send,"",id,{}}),"empty target");check(!encode(Frame{Op::Send,std::string(129,'x'),id,{}}),"peer bound");
    check(!encode(Frame{Op::Send,"\xed\xa0\x80",id,{}}),"surrogate");
    check(encode(Frame{Op::Send,"x",id,Bytes(MaxPayload)}).has_value(),"max payload");
    check(!encode(Frame{Op::Send,"x",id,Bytes(MaxPayload+1)}),"payload bound");
    Nonce s{},c{};for(unsigned i=0;i<32;++i){s[i]=i;c[i]=i+32;}
    check(authTranscript(peer,"2026-10-a",s,c)==authVector,"python auth transcript");
    check(!authTranscript(peer,"bad kid",s,c)&&!authTranscript("","a",s,c)&&!authTranscript(peer,std::string(65,'a'),s,c),"auth bounds");
    std::cout<<"RelayWire: all checks passed\n";
}
