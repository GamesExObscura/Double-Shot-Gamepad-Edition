// SPDX-License-Identifier: MIT
// Original, bounded transport. NFC writes permit only UID authentication and
// existing amiibo gameplay pages; UID/lock/config/password writes stay denied.
#include "gamepad/accessories.h"
#include "common/accessory_wire.h"
#include "common/accessory_extended.h"
#include "common/ir_probe_wire.h"
#include "transport/bridge_link.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "esp_timer.h"
#include "esp_log.h"
#include "gamepad/protocol/camera_control.h"
#include "lwip/sockets.h"
#include <atomic>
#include <cstdlib>
namespace a=doubleshot::accessory;
namespace ir=doubleshot::ir_probe;
namespace {
struct Control {unsigned size;bool extended;std::uint8_t data[a::MaxControl];};
struct Uplink {unsigned size;std::uint32_t id;a::Kind kind;std::uint8_t data[a::MaxMessage];};
struct Reply {unsigned size;std::uint32_t id;a::Kind kind;std::uint8_t data[a::MaxRpcReply];};
static_assert(offsetof(Reply,data)==offsetof(Uplink,data));
static std::uint8_t extendedControl[a::MaxExtendedControl];
std::atomic_bool extendedQueued{false};
QueueHandle_t controls,media,replies;
std::atomic<unsigned> capture{0};
doubleshot::camera_control::Startup cameraStartup;
unsigned cameraReceived{},cameraInvalid{},cameraQueued{},cameraDropped{};
std::int64_t cameraReport{};
unsigned serial=0;
std::uint32_t captureSeen{};
std::atomic_bool stopIr{false};bool irUsed=false;std::int64_t irLease=0;
struct Pending {bool active{},acknowledged{};a::Op op{};unsigned method{},command{},size{},sequence{},tries{};std::uint32_t id{};std::int64_t next{},deadline{};std::uint8_t data[20+a::MaxExtendedControl-8]{};} pending;
void result(a::Op op,std::uint32_t id,unsigned error,const std::uint8_t* body=nullptr,unsigned size=0){
    if(!id)return;
    if(size>a::MaxRpcReply-4){error=a::Unsupported;body=nullptr;size=0;}
    Reply out{};out.id=id;out.kind=a::Kind::Rpc;out.size=4+size;
    out.data[0]=std::uint8_t(op);out.data[1]=0;a::Put16(out.data+2,error);
    if(size)std::memcpy(out.data+4,body,size);
    if(replies)xQueueSend(replies,&out,0);
}
void sender(void*){
    Uplink item{};std::uint8_t fragment[256];
    for(;;){
        if(xQueueReceive(replies,&item,0)!=pdTRUE&&xQueueReceive(media,&item,pdMS_TO_TICKS(5))!=pdTRUE)continue;
        for(unsigned offset=0;offset<item.size;offset+=a::FragmentData){
            const auto n=a::Fragment(fragment,item.kind,item.id,item.data,item.size,offset);
            bridge_send(a::FragmentRecord,item.id,fragment,n);
        }
    }
}
}
void accessories_start(){
    controls=xQueueCreate(4,sizeof(Control));media=xQueueCreate(8,sizeof(Uplink));replies=xQueueCreate(2,sizeof(Reply));
    if(!controls||!media||!replies||xTaskCreate(sender,"accessory_usb",6144,nullptr,3,nullptr)!=pdPASS)abort();
}
bool accessories_submit(const std::uint8_t* p,std::size_t n,bool extended){
    if(!controls||n>a::MaxExtendedControl||(extended?!a::ExtendedControlValid(p,unsigned(n)):!a::ControlValid(p,n)&&!ir::Control(p,unsigned(n))))return false;
    const bool large=n>a::MaxControl;
    if(large){bool available=false;if(!extendedQueued.compare_exchange_strong(available,true))return false;std::memcpy(extendedControl,p,n);}
    Control item{};item.size=unsigned(n);item.extended=extended;if(!large)std::memcpy(item.data,p,n);
    if(xQueueSend(controls,&item,0)==pdTRUE)return true;
    if(large)extendedQueued=false;return false;
}
void accessories_stop_capture(){capture=0;stopIr=true;}
void accessories_poll(int fd,const void* address,unsigned& sequence,bool ready,std::uint8_t* uvc){
    const auto now=esp_timer_get_time();
    if(!ready){capture=0;irUsed=false;stopIr=false;if(pending.active){result(pending.op,pending.id,a::NotReady);pending.active=false;}}
    Control item{};
    while(controls&&xQueueReceive(controls,&item,0)==pdTRUE){
        const bool large=item.size>a::MaxControl;
        struct Release{bool active;~Release(){if(active)extendedQueued.store(false,std::memory_order_release);}} release{large};
        const auto* data=large?extendedControl:item.data;
        const auto op=a::Op(data[1]);const auto id=a::Le32(data+4);
        if(!ready){result(op,id,a::NotReady);continue;}
        if(op==a::Op::Capture){capture=data[8];captureSeen=std::uint32_t(now/1000);result(op,id,0);}
        else if(item.extended&&op==a::Op::IrLease){if(data[8]){irLease=now+3000000;stopIr=false;}else stopIr=true;result(op,id,0);}
        else if(pending.active){result(op,id,a::Busy);}
        else{
            pending={};pending.id=id;pending.op=op;pending.command=data[8];pending.method=op==a::Op::Ir?0x11:0x10;pending.sequence=sequence++&0xffff;
            pending.deadline=now+a::RpcTimeoutUs(op,data+8,item.size-8);
            if(item.extended){
                pending.size=a::ExtendedQuery(pending.data,pending.sequence,op,data+8,item.size-8);
                if(op==a::Op::Ir){irLease=now+3000000;stopIr=false;}
            }else if(op==a::Op::Ir){
                pending.size=ir::Query(pending.data,pending.sequence,data+8,item.size-8);
                irLease=now+3000000;stopIr=false;
            }else pending.size=a::GenericQuery(pending.data,pending.sequence,5,0x10,data+8,item.size-8);
            pending.active=pending.size!=0;
            if(!pending.active)result(op,id,a::Unsupported);
        }
    }
    if(ready&&irUsed&&!pending.active&&(stopIr||now>=irLease)){
        pending={};pending.op=a::Op::Ir;pending.command=3;pending.method=0x11;pending.sequence=sequence++&0xffff;
        const std::uint8_t close=3;pending.size=ir::Query(pending.data,pending.sequence,&close,1);pending.active=true;irLease=now+3000000;
        pending.deadline=now+1500000;
    }
    if(std::uint32_t(now/1000)-captureSeen>3000)capture=0;
    a::CaptureSettings(uvc,capture.load());
    cameraStartup.Update(bool(capture.load()&2),ready,now);
    cameraStartup.Poll(now,sequence,[&](const std::uint8_t* p,unsigned n){
        sendto(fd,p,n,0,static_cast<const sockaddr*>(address),sizeof(sockaddr_in));
    });
    if((capture.load()&2)&&now>=cameraReport){
        ESP_LOGI("camera","CAMERA_RX:configured=%u received=%u invalid=%u queued=%u dropped=%u",cameraStartup.Configured(),cameraReceived,cameraInvalid,cameraQueued,cameraDropped);
        cameraReport=now+5'000'000;
    }
    if(pending.active){
        if(now>=pending.deadline){result(pending.op,pending.id,a::Timeout);pending.active=false;}
        else if(!pending.acknowledged&&pending.tries<4&&now>=pending.next){
            ++pending.tries;sendto(fd,pending.data,pending.size,0,static_cast<const sockaddr*>(address),sizeof(sockaddr_in));pending.next=now+300000;
        }
    }
}
bool accessories_ack(const std::uint8_t* p,unsigned n){
    if(!pending.active||!p||n!=8||a::Le16(p)!=1||a::Le16(p+2)||a::Le16(p+4)||a::Le16(p+6)!=pending.sequence)return false;
    pending.acknowledged=true;return true;
}
bool accessories_reply(const std::uint8_t* p,unsigned n){
    if(cameraStartup.Reply(p,n))return true;
    if(!pending.active||!a::GenericReply(p,n,pending.sequence,5,pending.method))return false;
    if(pending.op==a::Op::Ir&&n>=21&&!a::Be16(p+16)&&!p[20]){
        if(pending.command==0)irUsed=true;else if(pending.command==3){irUsed=false;stopIr=false;}
    }
    result(pending.op,pending.id,a::Be16(p+16),p+20,n-20);pending.active=false;return true;
}
void accessories_receive(unsigned port,const std::uint8_t* p,unsigned n){
    const auto mask=capture.load();unsigned seq{};a::VideoHeader h;
    const bool mic=port==50121&&(mask&1)&&a::MicrophonePacket(p,n,seq);
    const bool camera=port==50120&&(mask&2)&&a::CameraPacket(p,n,h);
    if(port==50120&&(mask&2)){++cameraReceived;if(!camera)++cameraInvalid;}
    if((!mic&&!camera)||n>a::MaxMessage||!media)return;
    // Camera bursts must leave room for microphone packets when both are in use.
    if(camera&&(mask&1)&&uxQueueSpacesAvailable(media)<=2){++cameraDropped;return;}
    Uplink item{};item.kind=mic?a::Kind::Mic:a::Kind::Camera;item.id=++serial;if(!item.id)item.id=++serial;
    item.size=n;std::memcpy(item.data,p,n);const auto queued=xQueueSend(media,&item,0)==pdTRUE;
    if(camera){if(queued)++cameraQueued;else ++cameraDropped;}
}
void accessories_prepare_uvc(std::uint8_t* p,unsigned sequence){cameraStartup.Prepare(p,sequence);}
void accessories_uvc_reply(const std::uint8_t* p,unsigned sequence){cameraStartup.UvcReply(p,sequence);}
