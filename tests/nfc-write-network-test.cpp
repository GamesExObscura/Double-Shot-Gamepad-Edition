// SPDX-License-Identifier: MIT
#include "AllyLan.h"
#include "LinkNfcWrite.h"
#include "LinkNfcDemand.h"
#include "LinkAmiibo.h"
#include "LinkInputState.h"
#include <future>
#include <iostream>
#include <stdexcept>
#include <thread>
#include <source_location>
namespace a=gamepad::ally;namespace w=gamepad::link_nfc_write;
unsigned checks{};void Check(bool b,const std::source_location& at=std::source_location::current()){++checks;if(!b)throw std::runtime_error("NFC network check "+std::to_string(checks)+" line="+std::to_string(at.line()));}
struct Fixture{
 a::Key key=a::ParseKey("AF4EB1C928D7459810ADB57EE6DCA112"),nonce{};
 a::Host host{"127.0.0.1",key};a::Peer peer;bool ready{};std::uint64_t heartbeat{};a::Bytes write;
 template<class Done>void Pump(Done done){for(unsigned i=0;i<500&&!done();++i){
  if(ready&&a::Now()-heartbeat>40'000){std::array<std::uint8_t,128> input{};gamepad::link_state::Write(input.data(),false);input[119]|=8|32;Check(peer.Queue(a::Type::Input,input));heartbeat=a::Now();}
  host.Poll(true);if(!peer.Open())break;
  Check(peer.Poll([&](a::Type type,std::span<const std::uint8_t> bytes){
   if(type==a::Type::Challenge){std::copy(bytes.begin(),bytes.end(),nonce.begin());return peer.Queue(a::Type::Proof,a::Proof(key,nonce,1));}
   if(type==a::Type::Ready){ready=a::Same(bytes,a::Proof(key,nonce,2));return ready;}
   if(type==a::Type::NfcWant||type==a::Type::AmiiboResult)return true;
   if(type==a::Type::PhysicalAmiiboWrite){Check(a::VerifyFigure(key,nonce,type,bytes));write.assign(bytes.begin(),bytes.end());return true;}
   std::cerr<<"Unexpected host message "<<unsigned(type)<<'\n';return false;
  }));std::this_thread::sleep_for(std::chrono::milliseconds(2));
 }Check(done());}
};
int main(){try{
 Fixture f;Check(f.peer.Connect("127.0.0.1"));f.Pump([&]{return f.ready;});bool inputSeen=false;f.Pump([&]{inputSeen=inputSeen||f.host.TakeInput().size()==128;return inputSeen;});
 w::Tag before{};for(unsigned i=0;i<before.size();++i)before[i]=std::uint8_t(i*7+5);before[0]=4;before[3]=0x88^before[0]^before[1]^before[2];before[8]=before[4]^before[5]^before[6]^before[7];auto after=before;after[200]^=1;
 gamepad::link_nfc::HostDemand.Start();const auto generation=gamepad::link_nfc::HostDemand.Snapshot().generation;
 a::Bytes placement(536);for(unsigned i=0;i<4;++i)placement[i]=std::uint8_t(generation>>(8*i));std::copy(before.begin(),before.end(),placement.begin()+4);Check(f.peer.Queue(a::Type::PhysicalAmiibo,placement));
 std::optional<gamepad::link_amiibo::Inbox::Request> mount;f.Pump([&]{if(!mount)mount=gamepad::link_amiibo::HostInbox.Take();return bool(mount);});Check(mount->physical_generation==generation&&!mount->id);
 const auto token=w::HostMailbox.Mount(generation,mount->tag);Check(token!=0);gamepad::link_amiibo::HostInbox.Finish(mount->ticket,gamepad::link_amiibo::Result::Scanned);
 auto save=std::async(std::launch::async,[&]{return w::Save(token,after);});f.Pump([&]{return !f.write.empty();});Check(save.wait_for(std::chrono::milliseconds(0))!=std::future_status::ready);
 Check(f.write.size()==1104&&std::equal(before.begin(),before.end(),f.write.begin()+8)&&std::equal(after.begin(),after.end(),f.write.begin()+540));
 std::array<std::uint8_t,6> reply{};std::copy_n(f.write.begin(),4,reply.begin());Check(f.peer.Queue(a::Type::PhysicalAmiiboWritten,a::SignedFigure(f.key,f.nonce,a::Type::PhysicalAmiiboWritten,reply)));
 f.Pump([&]{return save.wait_for(std::chrono::milliseconds(0))==std::future_status::ready;});Check(save.get());
 f.write.clear();auto again=std::async(std::launch::async,[&]{return w::Save(token,before);});f.Pump([&]{return !f.write.empty();});Check(std::equal(after.begin(),after.end(),f.write.begin()+8));
 std::copy_n(f.write.begin(),4,reply.begin());reply[4]=2;reply[5]=255;Check(f.peer.Queue(a::Type::PhysicalAmiiboWritten,a::SignedFigure(f.key,f.nonce,a::Type::PhysicalAmiiboWritten,reply)));f.Pump([&]{return again.wait_for(std::chrono::milliseconds(0))==std::future_status::ready;});Check(!again.get());
 f.write.clear();auto interrupted=std::async(std::launch::async,[&]{return w::Save(token,before);});f.Pump([&]{return !f.write.empty();});f.peer.Close();f.host.Poll(false);Check(interrupted.wait_for(std::chrono::milliseconds(200))==std::future_status::ready&&!interrupted.get());
 Check(!w::Save(token,after));
 auto signed_reply=a::SignedFigure(f.key,f.nonce,a::Type::PhysicalAmiiboWritten,reply);signed_reply[4]^=1;Check(!a::VerifyFigure(f.key,f.nonce,a::Type::PhysicalAmiiboWritten,signed_reply));
 std::cout<<"PASS "<<checks<<" actual authenticated host NFC write checks: physical placement, pending save until signed result, exact snapshots, verified baseline advance, failure, disconnect cancellation and tamper rejection. Native RF boundary separately simulated.\n";
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
