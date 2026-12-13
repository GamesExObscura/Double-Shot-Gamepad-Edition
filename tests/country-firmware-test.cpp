// SPDX-License-Identifier: GPL-3.0-only
// Compile the actual firmware country implementation; SDK/flash/clock are stubs.
#include <map>
#include <string>
#include <vector>
#include <array>
#include <cstring>
#include <iostream>
#include <stdexcept>
#include <cstdint>
#include "esp_app_desc.h"
#include "../firmware/src/network/CountryWire.h"
static std::map<std::string,std::string> flash{{"toffee/psk","fixture-pair-secret"},{"toffee/paired","1"},{"toffee/chan","44"}};
static std::string applied;static bool legacy=true,failCommit=false;static int64_t clockUs=0;static unsigned boots=0,writes=0,checks=0;
static std::array<uint8_t,8> reply{};static uint32_t replyId;
#include "../firmware/src/network/country_config.cpp"
static esp_app_desc_t description{"DS27-upload-one"};
const esp_app_desc_t* esp_app_get_description(){return &description;}
esp_err_t esp_wifi_set_country_code(const char* cc,bool automatic){if(automatic||ds_country_index(ds_country_pack(cc))<0)return 1;applied=cc;return 0;}
esp_err_t nvs_open(const char* name,int,nvs_handle_t* h){if(std::string(name)!="ds_region")throw std::runtime_error("Touched pairing namespace");*h=1;return 0;}
esp_err_t nvs_get_str(nvs_handle_t,const char* key,char* value,size_t* n){const auto i=flash.find(std::string("ds_region/")+key);if(i==flash.end())return 1;if(*n<i->second.size()+1)return 1;memcpy(value,i->second.c_str(),i->second.size()+1);*n=i->second.size()+1;return 0;}
esp_err_t nvs_set_str(nvs_handle_t,const char* key,const char* value){if(std::string(key)!="country"&&std::string(key)!="upload")throw std::runtime_error("Unexpected NVS key");if(failCommit)return 1;flash[std::string("ds_region/")+key]=value;++writes;return 0;}
esp_err_t nvs_commit(nvs_handle_t){return failCommit?1:0;}void nvs_close(nvs_handle_t){}
bool paired_profile_load(uint8_t* channel){*channel=44;return legacy;}
int64_t esp_timer_get_time(){return clockUs;}void esp_restart(){++boots;}
void bridge_send(uint8_t type,uint32_t sequence,const void* data,size_t length){if(type!=DS_COUNTRY_RESPONSE||length!=8)throw std::runtime_error("Bad country response");memcpy(reply.data(),data,length);replyId=sequence;}
static void require(bool ok){++checks;if(!ok)throw std::runtime_error("Country firmware check "+std::to_string(checks));}
static void cold(){strcpy(active,"US");configured=false;saved=0;restart_at=0;country_config_init();}
static std::array<uint8_t,8> request(const char* cc){return {1,1,uint8_t(cc[0]),uint8_t(cc[1]),'D','S','R','G'};}
int main(){try{
 const auto pairing=flash;legacy=false;cold();require(!country_config_ready());require(applied=="US");
 auto us=request("US");country_config_request(1,us.data(),8);require(country_config_ready());require(replyId==1&&reply[1]==0&&reply[4]==1);
 cold();require(country_config_ready()&&applied=="US");
 for(const auto& cc:ds_countries){
  const auto p=request(cc.code);require(ds_country_valid_request(p.data(),8));
  const auto previous=applied;country_config_request(42,p.data(),8);require(replyId==42);require(reply[1]==(previous==cc.code?0:1));
  if(previous!=cc.code){require(!country_config_ready());const auto b=boots;clockUs=restart_at-1;country_config_poll();require(boots==b);++clockUs;country_config_poll();require(boots==b+1);}
  cold();require(applied==cc.code&&configured&&country_config_ready());
  for(const auto& [key,value]:pairing)require(flash.at(key)==value);
 }
 const auto before=flash;const auto wr=writes;
 for(const auto* cc:{"ZZ","01","us","U1"}){const auto p=request(cc);country_config_request(7,p.data(),8);require(reply[1]==2&&flash==before);}
 auto bad=request("US");for(unsigned n=0;n<8;++n){country_config_request(7,bad.data(),n);require(reply[1]==2);}bad[4]=0;country_config_request(7,bad.data(),8);require(reply[1]==2&&writes==wr);
 failCommit=true;const auto p=request("US");country_config_request(8,p.data(),8);require(reply[1]==3&&flash==before);failCommit=false;
 std::array<uint8_t,8> query{1,0,0,0,'D','S','R','G'};country_config_request(91,query.data(),8);require(replyId==91&&reply[1]==0&&writes==wr);
 // Same image, ordinary power cycles and all host restarts preserve confirmation.
 for(unsigned i=0;i<10;++i){cold();require(configured&&applied=="TW");}
 // Firmware and upload IDs never invalidate a saved radio region.
 strcpy(description.version,"DS35-upload-two");cold();require(configured&&applied=="TW");
 auto tw=request("TW");country_config_request(100,tw.data(),8);require(configured&&reply[4]==1);
 cold();require(configured&&applied=="TW");
 strcpy(description.version,"DS35-new-firmware");cold();require(configured&&applied=="TW");
 for(const auto& [key,value]:pairing)require(flash.at(key)==value);
 flash["ds_region/upload"]="legacy-upload-id";cold();require(configured&&applied=="TW");
 const auto retained=flash;country_config_request(101,tw.data(),8);require(flash==retained); // no rewrite for updates/same country
 flash.erase("ds_region/upload");flash.erase("ds_region/country");legacy=true;cold();require(applied=="US"&&!country_config_ready()&&!configured);require(flash==pairing);
 flash["ds_region/country"]="ZZ";cold();require(!configured&&!country_config_ready());
 std::cout<<"PASS "<<checks<<" actual firmware checks: 44 countries, region survives changed firmware/upload IDs, legacy upload keys ignored, same-country no-write, fresh/invalid-region installer gate, delayed country-change restart and untouched pairing namespace. SDK/NVS/clock stubs; no hardware claim.\n";
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
