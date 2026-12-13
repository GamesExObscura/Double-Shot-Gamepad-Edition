// SPDX-License-Identifier: MIT
#include "AccessoryExtended.h"
#include "DeviceProtocol.h"
#include "transport/record_parser.h"
#include "common/record.h"
#include <cassert>
#include <iostream>
#include <vector>
namespace a=doubleshot::accessory;
namespace d=doubleshot::device;
struct Fixture {
 record_parser_t parser{};std::array<std::uint8_t,VF_MAX_BYTES> payload{};
 unsigned type{},length{},video{},accessory{},country{},audio{},legacy{};
 Fixture(){parser.context=this;
  parser.reserve=[](void* p,uint8_t t,uint32_t,uint32_t n){auto& f=*static_cast<Fixture*>(p);assert(n<=f.payload.size());f.type=t;f.length=n;return f.payload.data();};
  parser.finish=[](void* p,uint32_t crc){auto& f=*static_cast<Fixture*>(p);assert(d::Crc(std::span(f.payload).first(f.length))==crc);
   if(f.type==VF_RECORD_TYPE){assert(f.length==VF_MAX_BYTES);++f.video;}
   else if(f.type==a::ExtendedControlRecord){assert(a::ExtendedControlValid(f.payload.data(),f.length));++f.accessory;}
   else if(f.type==DS_COUNTRY_REQUEST){assert(ds_country_valid_request(f.payload.data(),f.length));++f.country;}
   else if(f.type==AUDIO_DATA_ADPCM)++f.audio;
   else if(f.type==a::ControlRecord)++f.legacy;
   else assert(false);
  };
 }
 void Send(unsigned type,std::span<const std::uint8_t> p,unsigned split){std::vector<std::uint8_t> wire(20+p.size());record_encode(wire.data(),"TVU1",uint8_t(type),1,p.data(),p.size());for(unsigned i=0;i<wire.size();i+=split)record_feed(&parser,wire.data()+i,std::min<size_t>(split,wire.size()-i));}
};
int main(){
 static_assert(a::ExtendedControlRecord!=VF_RECORD_TYPE&&a::ExtendedControlRecord!=DS_COUNTRY_REQUEST);
 std::array<std::uint8_t,524> raw{};raw[0]=10;raw[1]=1;a::PutBe16(raw.data()+2,1000);a::PutBe16(raw.data()+6,500);a::PutBe16(raw.data()+8,1);a::PutBe16(raw.data()+10,8);raw[12]=0x60;
 std::array<std::uint8_t,a::MaxExtendedControl> control{};const auto n=a::ExtendedControl(control.data(),a::Op::Nfc,1,raw.data(),unsigned(raw.size()));assert(n==532);
 std::array<std::uint8_t,VF_MAX_BYTES> picture{};std::array<std::uint8_t,ADPCM_BLOCK_BYTES> audio{};
 const std::array<std::uint8_t,8> country{1,0,0,0,'D','S','R','G'};const std::array<std::uint8_t,2> startup{0,1};std::array<std::uint8_t,80> small{};const auto m=a::Control(small.data(),a::Op::Nfc,2,startup.data(),unsigned(startup.size()));
 for(unsigned split:{1u,7u,20u,64u,768u,4096u}){Fixture f;
  for(unsigned i=0;i<4;++i){f.Send(VF_RECORD_TYPE,picture,split);f.Send(a::ExtendedControlRecord,std::span(control).first(n),split);f.Send(AUDIO_DATA_ADPCM,audio,split);f.Send(DS_COUNTRY_REQUEST,country,split);f.Send(a::ControlRecord,std::span(small).first(m),split);}
  assert(f.video==4&&f.accessory==4&&f.country==4&&f.audio==4&&f.legacy==4);
 }
 std::cout<<"PASS production USB parser: 120 mixed video780/accessory532/audio/country/legacy records at six split sizes; distinct message IDs and CRC dispatch.\n";
}
