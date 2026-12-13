// SPDX-License-Identifier: GPL-3.0-only
// DoubleShot GamePad Edition modification, 2026-12-10.
// Pairing remains exclusively in Toffee's existing "toffee" namespace.
#include "country_config.h"
#include "CountryWire.h"
#include "transport/bridge_link.h"
#include "esp_wifi.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "esp_log.h"
#include "nvs.h"
#include <atomic>
static char active[3]="US"; // Preserve the existing US private build when migrating.
static std::atomic_uint saved{0};
static std::atomic_bool configured{false};
static std::atomic_int64_t restart_at{0};
void country_config_init() {
 configured=false;restart_at=0;
 nvs_handle_t store;
 if(nvs_open("ds_region",NVS_READONLY,&store)==ESP_OK){
  char cc[3]={};size_t length=sizeof(cc);
  if(nvs_get_str(store,"country",cc,&length)==ESP_OK && length==3 &&
     ds_country_index(ds_country_pack(cc))>=0){
   memcpy(active,cc,3);
   // Region is installation configuration, independent of application version.
   // An app-only firmware update keeps the existing ds_region namespace.
   configured=true;
  }
  nvs_close(store);
 }
 // Apply the SDK's country/PHY limits before starting the AP. Never erase NVS.
 ESP_ERROR_CHECK(esp_wifi_set_country_code(active,false));
 saved=ds_country_pack(active);
 ESP_LOGI("ds_region","DoubleShot GamePad Edition country=%s selected=%d",active,int(configured.load()));
}
bool country_config_ready() {return !restart_at.load() && configured.load();}
static void report(uint32_t sequence,uint8_t status) {
 const unsigned cc=saved.load();
 const uint8_t p[DS_COUNTRY_BYTES]={1,status,uint8_t(cc),uint8_t(cc>>8),uint8_t(configured.load()),0,0,0};
 bridge_send(DS_COUNTRY_RESPONSE,sequence,p,sizeof(p));
}
void country_config_report(uint32_t sequence) {report(sequence,restart_at.load()?1:0);}
void country_config_request(uint32_t sequence,const uint8_t* p,size_t size) {
 if(!ds_country_valid_request(p,size)){report(sequence,2);return;}
 if(!p[1]){country_config_report(sequence);return;}
 if(restart_at.load()){report(sequence,1);return;}
 const unsigned cc=ds_country_pack((const char*)p+2);
 if(configured && saved==cc){report(sequence,0);return;}
 nvs_handle_t store;
 if(nvs_open("ds_region",NVS_READWRITE,&store)!=ESP_OK){report(sequence,3);return;}
 const char value[3]={char(p[2]),char(p[3]),0};
 esp_err_t result=nvs_set_str(store,"country",value);
 const esp_err_t commit=result==ESP_OK?nvs_commit(store):result;
 nvs_close(store);
 if(commit!=ESP_OK){report(sequence,3);return;}
 saved=cc;configured=true;
 // Only the announce task reboots, after the USB acknowledgement has drained.
 // No pairing reset, profile rewrite or partition/NVS erase is involved.
 if(cc!=ds_country_pack(active))restart_at=esp_timer_get_time()+750000;
 report(sequence,restart_at.load()?1:0);
}
void country_config_poll() {
 const int64_t deadline=restart_at.load();
 if(deadline && esp_timer_get_time()>=deadline)esp_restart();
}
