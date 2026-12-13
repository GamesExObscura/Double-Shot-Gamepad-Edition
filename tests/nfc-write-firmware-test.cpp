// SPDX-License-Identifier: MIT
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>
#include "gamepad/accessories.cpp"
std::int64_t clockUs=1'000'000;std::vector<std::uint8_t> sent;unsigned checks{};
std::int64_t esp_timer_get_time(){return clockUs;}
int sendto(int,const void* p,std::size_t n,int,const sockaddr*,unsigned){sent.assign(static_cast<const std::uint8_t*>(p),static_cast<const std::uint8_t*>(p)+n);return int(n);}
void bridge_send(std::uint8_t,std::uint32_t,const void*,std::size_t){}
void Check(bool b){++checks;if(!b)throw std::runtime_error("NFC write firmware check "+std::to_string(checks));}
int main(){try{
 accessories_start();unsigned sequence=9;std::uint8_t uvc[48]{};sockaddr_in address{};
 std::array<std::uint8_t,524> raw{};raw[0]=0x0a;raw[6]=1;raw[7]=0xf4;raw[12]=0x1b;a::PutBe16(raw.data()+8,5);a::PutBe16(raw.data()+10,2);raw[13]=0xaa;raw[14]=0x55;raw[15]=0x12;raw[16]=0x34;
 std::array<std::uint8_t,532> wire{};auto n=a::ExtendedControl(wire.data(),a::Op::Nfc,1,raw.data(),524);Check(n==532&&accessories_submit(wire.data(),n,true));
 accessories_poll(0,&address,sequence,true,uvc);Check(pending.active&&sent.size()==544&&sent[32]==0x1b&&std::equal(raw.begin()+13,raw.begin()+17,sent.begin()+33));
 std::vector<std::uint8_t> reply(25);reply[0]=2;a::Put16(reply.data()+4,17);a::Put16(reply.data()+6,pending.sequence);reply[8]=0x7e;reply[9]=1;reply[13]=9;reply[14]=5;reply[15]=0x10;a::PutBe16(reply.data()+18,5);reply[22]=2;reply[23]=reply[24]=0x80;
 Check(accessories_reply(reply.data(),unsigned(reply.size())));Uplink out{};Check(xQueueReceive(replies,&out,0)==pdTRUE&&out.id==1&&out.size==9&&out.data[8]==0x80);
 raw.fill(0);raw[0]=0x0a;raw[6]=1;raw[7]=0xf4;raw[12]=0xa2;raw[13]=4;raw[14]=1;raw[15]=2;raw[16]=3;raw[17]=4;a::PutBe16(raw.data()+8,6);a::PutBe16(raw.data()+10,1);
 n=a::ExtendedControl(wire.data(),a::Op::Nfc,2,raw.data(),524);Check(n==532&&accessories_submit(wire.data(),n,true));accessories_poll(0,&address,sequence,true,uvc);
 Check(pending.active&&sent[32]==0xa2&&sent[33]==4&&sent[37]==4);
 const auto keep=sent;std::array<std::uint8_t,8> ack{1};a::Put16(ack.data()+6,pending.sequence);Check(accessories_ack(ack.data(),8));clockUs+=900'000;accessories_poll(0,&address,sequence,true,uvc);Check(sent==keep&&pending.active);
 accessories_poll(0,&address,sequence,false,uvc);Check(xQueueReceive(replies,&out,0)==pdTRUE&&out.id==2&&a::Le16(out.data+2)==a::NotReady&&!pending.active);
 for(unsigned p:{0u,2u,3u,13u,21u,31u,130u,131u,132u,133u,134u,255u}){raw[13]=std::uint8_t(p);Check(!a::ExtendedControl(wire.data(),a::Op::Nfc,3,raw.data(),524));}
 for(unsigned p:{4u,12u,32u,39u,40u,129u}){raw[13]=std::uint8_t(p);Check(a::ExtendedControl(wire.data(),a::Op::Nfc,3,raw.data(),524)==532);}
 delete controls;delete media;delete replies;
 std::cout<<"PASS "<<checks<<" real C5 accessory module write checks: exact authentication/page datagrams, reply fragments, ACK retry fencing, link-loss failure and immutable/config/lock/password rejection. Simulated radio boundary.\n";
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
