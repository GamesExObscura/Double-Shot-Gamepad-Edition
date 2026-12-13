// SPDX-License-Identifier: MIT
#include "RawNfcWrite.h"
#include "LinkNfcWrite.h"
#include <iostream>
#include <stdexcept>
#include <source_location>
#include <vector>
namespace a=doubleshot::accessory;namespace n=doubleshot::physical_nfc;
unsigned checks{};
void Check(bool b,const std::source_location& at=std::source_location::current()){++checks;if(!b)throw std::runtime_error("NFC write check line="+std::to_string(at.line()));}
n::Tag Tag(){n::Tag t{};for(unsigned i=0;i<t.size();++i)t[i]=std::uint8_t(i*13+7);t[0]=4;t[3]=0x88^t[0]^t[1]^t[2];t[8]=t[4]^t[5]^t[6]^t[7];return t;}
struct Fixture{
 a::RawNfcWrite writer;n::Tag before=Tag(),after=before,rf=before;std::uint64_t now=1'000'000;
 unsigned starts{},writes{},auths{},error{},pages{};bool done{},auth{},badAuth{},badAck{},badVerify{},replace{},drop{},badShutdown{},cancelOnWrite{},sameDataCheck{};
 std::vector<std::uint8_t> pending;std::vector<unsigned> written;
 Fixture(){after[20]^=1;after[192]^=3;after[16]^=2;}
 void Run(){
  Check(writer.Begin(before,after,now,sameDataCheck));
  for(unsigned step=0;step<9000&&writer.Active();++step){
   writer.Input(2,now);
   std::vector<std::uint8_t> packet;bool ext{};
   writer.Poll(now,[&](bool e,const std::uint8_t* p,unsigned size){ext=e;packet.assign(p,p+size);Check(e?a::ExtendedRequest(a::Op::Nfc,p,size):a::ReadOnlyNfc(p,size));return true;});
   if(!packet.empty()){
    if(!ext){
     if(packet[0]==0){++starts;auth=false;if(replace&&starts==2){rf[1]^=1;rf[3]=0x88^rf[0]^rf[1]^rf[2];}}
     const std::uint8_t result=badShutdown&&writes&&packet[0]==6?15:0;writer.Reply(0,&result,1,now);
    }else if(packet[0]==0x0a){
     pending.clear();const auto cmd=packet[12];
     if(cmd==0x60)pending={0,4,4,2,1,0,0x11,3};
     else if(cmd==0x30)pending.assign(rf.begin()+packet[13]*4,rf.begin()+packet[13]*4+16);
     else if(cmd==0x3a){const unsigned from=packet[13]*4,to=(packet[14]+1)*4;pending.assign(rf.begin()+from,rf.begin()+to);if(badVerify&&auth&&writes)pending[0]^=1;}
     else if(cmd==0x1b){++auths;const auto pwd=n::Password(before);Check(std::equal(pwd.begin(),pwd.end(),packet.begin()+13));auth=!badAuth;pending=badAuth?std::vector<std::uint8_t>{4}:std::vector<std::uint8_t>{0x80,0x80};}
     else if(cmd==0xa2){
      Check(auth&&n::WritablePage(packet[13]));
      if(cancelOnWrite){writer.Stop(now);pending={10};}
      else if(drop&&writes){const std::uint8_t result=1;writer.Reply(0,&result,1,now);now+=20'001;continue;}
      else if(badAck)pending={4};
      else{std::copy_n(packet.begin()+14,4,rf.begin()+packet[13]*4);written.push_back(packet[13]);++writes;pending={10};}
     }else Check(false);
     const std::uint8_t ok=0;writer.Reply(0,&ok,1,now);
    }else{
     Check(packet[0]==0x0b);std::vector<std::uint8_t> response(3+pending.size());a::PutBe16(response.data()+1,unsigned(pending.size()));std::copy(pending.begin(),pending.end(),response.begin()+3);writer.Reply(0,response.data(),unsigned(response.size()),now);
    }
   }
   now+=20'001;
  }
  done=writer.Take(error,pages);Check(!writer.Active()&&done);
 }
};
int main(){try{
 Fixture good;good.Run();Check(!good.error&&good.rf==good.after&&good.writes==3&&good.pages==3&&good.written.back()==4);
 Fixture all;for(unsigned p=0;p<133;++p)if(n::WritablePage(p))for(unsigned i=0;i<4;++i)all.after[p*4+i]^=0x5a;all.Run();Check(!all.error&&all.rf==all.after&&all.writes==107&&all.written.back()==4);
 for(unsigned i=0;i<532;++i)if(!n::WritablePage(i/4)){auto changed=Tag();changed[i]^=1;a::RawNfcWrite w;Check(!w.Begin(Tag(),changed,1));}
 Fixture stale;stale.rf[25]^=1;stale.Run();Check(stale.error&&!stale.writes&&!stale.auths);
 Fixture swapped;swapped.replace=true;swapped.Run();Check(swapped.error&&!swapped.writes&&!swapped.auths);
 Fixture auth;auth.badAuth=true;auth.Run();Check(auth.error&&!auth.writes);
 Fixture nak;nak.badAck=true;nak.Run();Check(nak.error&&!nak.writes);
 Fixture verify;verify.badVerify=true;verify.Run();Check(verify.error&&verify.writes==3);
 Fixture partial;partial.drop=true;partial.Run();Check(partial.error&&partial.writes==1&&partial.pages==1);
 Fixture shutdown;shutdown.badShutdown=true;shutdown.Run();Check(shutdown.error&&shutdown.writes==3);
 Fixture cancel;cancel.cancelOnWrite=true;cancel.Run();Check(cancel.error&&!cancel.writes);
 Fixture noop;noop.after=noop.before;noop.Run();Check(!noop.error&&!noop.writes&&!noop.auths);
 Fixture same;same.after=same.before;same.sameDataCheck=true;same.Run();Check(!same.error&&same.writes==1&&same.auths==1&&same.rf==same.before);
 // A page write is accepted only in its exact bounded envelope; neither the
 // generic read policy nor any other page/opcode gains write permission.
 std::array<std::uint8_t,524> raw{};raw[0]=0x0a;raw[6]=1;raw[7]=0xf4;a::PutBe16(raw.data()+8,6);a::PutBe16(raw.data()+10,1);raw[12]=0xa2;
 for(unsigned page=0;page<256;++page){raw[13]=std::uint8_t(page);Check(a::ExtendedRequest(a::Op::Nfc,raw.data(),524)==n::WritablePage(page));Check(!a::RawNfcRead(raw.data(),524));}
 raw[13]=4;raw[523]=1;Check(!a::ExtendedRequest(a::Op::Nfc,raw.data(),524));
 namespace nw=gamepad::link_nfc_write;nw::Mailbox box;const auto now=nw::Now();box.Available(true,now);auto token=box.Mount(7,good.before);Check(token!=0);unsigned id{},error{};
 Check(!box.Begin(token,good.after,id,now));nw::Request request{};Check(box.TakeRequest(request,now)&&request.generation==7&&request.before==good.before&&request.after==good.after);
 Check(!box.TakeResult(id,error,now));Check(!box.Complete(id+1,0));Check(box.Complete(id,0));Check(box.TakeResult(id,error,now)&&!error);
 Check(!box.Begin(token,good.before,id,now));Check(box.TakeRequest(request,now)&&request.before==good.after);box.Disconnect();Check(box.TakeResult(id,error,now)&&error==nw::NotReady);Check(box.Begin(token,good.after,id,now)==nw::NotReady);
 box.Available(true,nw::Now());token=box.Mount(8,good.before);Check(!box.Begin(token,good.after,id,nw::Now()));Check(box.TakeResult(id,error,nw::Now()+56'000'000)&&error==nw::Timeout);
 std::cout<<"PASS "<<checks<<" physical NFC write checks:107-page verified save, immutable ranges, stale/replaced tag, auth/ACK failure, partial removal, failed readback/shutdown, cancellation, signed-path mailbox lifetime and timeout. RF is simulated; no physical write claim.\n";
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
