// SPDX-License-Identifier: MIT
#include "GuestIrBridge.h"
#include <fstream>
#include <iostream>
#include <regex>
#include <stdexcept>
#include <vector>
unsigned checks{};void Check(bool b){++checks;if(!b)throw std::runtime_error("Fit Meter bridge check "+std::to_string(checks));}
int main(int argc,char** argv){try{
 Check(argc==2);std::ifstream f(argv[1]);Check(bool(f));const std::string json((std::istreambuf_iterator<char>(f)),{});
 std::regex hex("\"RequestHex\": \"([0-9a-f]+)\"");unsigned vectors{};
 for(auto it=std::sregex_iterator(json.begin(),json.end(),hex);it!=std::sregex_iterator();++it){
  const auto text=(*it)[1].str();std::vector<std::uint8_t> wire;for(unsigned i=0;i<text.size();i+=2)wire.push_back(std::uint8_t(std::stoul(text.substr(i,2),nullptr,16)));
  std::array<std::uint8_t,520> normalized{};unsigned bytes{};Check(gamepad::guest_ir::Normalize(wire,normalized,bytes));Check(bytes==wire.size());
  if(wire[0]==1){const unsigned count=doubleshot::ir_transport::Be16(wire.data()+1),head=(wire[5]&0x40)?4:3;
   Check(std::equal(wire.begin()+3+head,wire.begin()+2+count,normalized.begin()+3+head)); // preserves reply size and app payload
  }
  gamepad::link_ir::Mailbox box;box.StatusReport(true,0,false,gamepad::link_ir::Now());std::array<std::uint8_t,520> output{};
  Check(!gamepad::guest_ir::Exchange(box,2,wire,output,[&]{gamepad::link_ir::Request request{};Check(box.TakeRequest(request,gamepad::link_ir::Now()));Check(request.bytes==bytes&&std::equal(normalized.begin(),normalized.begin()+bytes,request.data.begin()));
   if(wire[0]==2){const std::array<std::uint8_t,8> reply{0,0,5,0xa5,0x7f,0x81,2,0x98};Check(box.Complete(request.id,0,reply));}
   else{const std::array<std::uint8_t,1> reply{0};Check(box.Complete(request.id,0,reply));}
  }));
  if(wire[0]==2)Check(output[1]==0&&output[2]==5&&output[4]==0x7f);++vectors;
 }
 Check(vectors==10);
 // Shared native scratch buffers are accepted without leaking unused data.
 for(auto opcode:{0u,2u,3u}){std::array<std::uint8_t,520> scratch{};scratch.fill(0xa7);scratch[0]=std::uint8_t(opcode);
  if(!opcode){const std::array<std::uint8_t,8> open{0,5,220,0,0,10,0xdc,0};std::copy(open.begin(),open.end(),scratch.begin());}
  std::array<std::uint8_t,520> output{};unsigned size{};Check(gamepad::guest_ir::Normalize(scratch,output,size)&&size==(!opcode?8:1));
 }
 gamepad::link_ir::Mailbox box;auto now=gamepad::link_ir::Now();box.StatusReport(true,3,true,now);Check(box.ReadStatus(now).flags==3);box.ClearEvent();Check(box.ReadStatus(gamepad::link_ir::Now()).flags==2);Check(box.ReadStatus(now+25'000).flags==3);
 box.StatusReport(true,2,true,now+30'000);box.StatusReport(true,3,true,now+31'000);Check(box.ReadStatus(now+31'000).flags==3);box.Disconnect();Check(!box.ReadStatus(now+31'000).available);
 for(auto name:{"CCRCDCPerIrdaControl","VPADBASEGetIRCStatus","VPADBASEClearIRCEvent"})for(auto module:{"nsysccr","vpadbase"})Check(!gamepad::guest_ir::Export(false,module,name));
 std::cout<<"PASS "<<checks<<" real Wii Fit U wire bridge checks:10 actual-game-generated vectors, unchanged expected-length/application data, native replies, event clear/rearm, shared scratch and Handheld export bypass. RF not tested.\n";
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
