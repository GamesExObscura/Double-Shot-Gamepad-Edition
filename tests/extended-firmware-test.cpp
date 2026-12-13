// SPDX-License-Identifier: MIT
// Actual firmware accessory queue/RPC implementation, deterministic SDK edges.
#include <iostream>
#include <vector>
#include <stdexcept>
#include <array>
#include <string>
#include "gamepad/accessories.cpp"
#include "DeviceProtocol.h"
std::int64_t clockUs=1'000'000;std::vector<std::uint8_t> datagram;unsigned sends{},checks{};
std::int64_t esp_timer_get_time(){return clockUs;}
int sendto(int,const void* p,std::size_t n,int,const sockaddr*,unsigned){datagram.assign(static_cast<const std::uint8_t*>(p),static_cast<const std::uint8_t*>(p)+n);++sends;return int(n);}
void bridge_send(std::uint8_t,std::uint32_t,const void*,std::size_t){}
void Check(bool b){++checks;if(!b)throw std::runtime_error("extended firmware check "+std::to_string(checks));}
int main(){try{
    accessories_start();unsigned sequence=20;std::uint8_t uvc[48]{};sockaddr_in address{};
    auto poll=[&](bool ready=true){accessories_poll(0,&address,sequence,ready,uvc);};
    auto result=[&](unsigned id,unsigned error,unsigned bytes=0){Uplink out{};Check(xQueueReceive(replies,&out,0)==pdTRUE);Check(out.id==id&&out.size==bytes+4&&a::Le16(out.data+2)==error);};
    auto reply=[&](unsigned bytes=1){std::vector<std::uint8_t> p(20+bytes);p[0]=2;a::Put16(p.data()+4,unsigned(p.size())-8);a::Put16(p.data()+6,pending.sequence);p[8]=0x7e;p[9]=1;p[13]=9;p[14]=5;p[15]=std::uint8_t(pending.method);a::PutBe16(p.data()+18,bytes);Check(accessories_reply(p.data(),unsigned(p.size())));};
    std::array<std::uint8_t,524> raw{};raw[0]=0x0a;raw[1]=1;a::PutBe16(raw.data()+2,1000);raw[6]=1;raw[7]=0xf4;a::PutBe16(raw.data()+8,1);a::PutBe16(raw.data()+10,8);raw[12]=0x60;
    std::array<std::uint8_t,532> wire{};const auto size=a::ExtendedControl(wire.data(),a::Op::Nfc,1,raw.data(),unsigned(raw.size()));Check(size==532&&!a::ControlValid(wire.data(),size));
    Check(accessories_submit(wire.data(),size,true));Check(extendedQueued);auto second=wire;a::Put32(second.data()+4,2);Check(!accessories_submit(second.data(),size,true));
    poll();Check(!extendedQueued&&pending.active&&pending.size==544&&pending.deadline==clockUs+2'000'000&&datagram[20]==0x0a&&datagram[32]==0x60);
    const auto immutable=datagram;Check(accessories_submit(second.data(),size,true));poll();result(2,a::Busy);Check(!extendedQueued&&std::equal(immutable.begin(),immutable.end(),pending.data));
    std::array<std::uint8_t,8> ack{1};a::Put16(ack.data()+6,pending.sequence+1);Check(!accessories_ack(ack.data(),8));a::Put16(ack.data()+6,pending.sequence);Check(accessories_ack(ack.data(),8));
    const auto sent=sends;clockUs+=1'800'000;poll();Check(pending.active&&sends==sent);reply();result(1,0,1);
    Check(accessories_submit(wire.data(),size,true));poll(false);result(1,a::NotReady);Check(!extendedQueued&&!pending.active);
    Check(accessories_submit(wire.data(),size,true));poll();clockUs=pending.deadline;poll();result(1,a::Timeout);Check(!pending.active);
    // A full small-control queue must release the static large slot on failure.
    std::array<std::uint8_t,9> capture{1,1,0,0,9,0,0,0,1};for(unsigned i=0;i<4;++i)Check(accessories_submit(capture.data(),9));
    Check(!accessories_submit(wire.data(),size,true)&&!extendedQueued);poll(false);replies->data.clear();
    // All pre-existing native NFC responses still fit the smaller RPC queue.
    const std::array<std::uint8_t,2> start{0,1};std::array<std::uint8_t,80> small{};const auto n=a::Control(small.data(),a::Op::Nfc,12,start.data(),2);Check(accessories_submit(small.data(),n));poll();reply(1008);result(12,0,1008);
    Check(accessories_submit(small.data(),n));poll();reply(1024);result(12,a::Unsupported);
    std::array<std::uint8_t,8> ir{0,0x13,0x88,0,0,6,0,2};const auto irn=a::ExtendedControl(wire.data(),a::Op::Ir,13,ir.data(),8);Check(irn==16&&accessories_submit(wire.data(),irn,true));poll();Check(pending.method==0x11&&pending.deadline==clockUs+5'500'000);
    a::Put16(ack.data()+6,pending.sequence);Check(accessories_ack(ack.data(),8));clockUs+=5'000'000;poll();Check(pending.active);reply();result(13,0,1);Check(irUsed); // opened transport, not a fabricated connected-status report
    for(unsigned opcode:{0x1bu,0xa2u,0xa0u,0xc2u,0x50u}){auto bad=raw;bad[12]=std::uint8_t(opcode);Check(!a::ExtendedControl(wire.data(),a::Op::Nfc,14,bad.data(),524));}
    Check(controls->count==4&&media->count==8&&replies->count==2&&replies->size==sizeof(Reply)&&sizeof(Reply)<sizeof(Uplink));
    delete controls;delete media;delete replies;
    std::cout<<"PASS "<<checks<<" actual extended firmware checks: static532byte ownership/Busy/NotReady/full-queue release, matching ACK suppresses retransmits, native deadlines, unchanged1008byte NFC replies, overflow rejection, IR transport bounds and denied tag writes. Stub USB/RF boundaries; no hardware claim.\n";
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
