// SPDX-License-Identifier: GPL-3.0-only
// Separate Toffee-derived USB/media worker; no Double Shot GPL-2-only code is linked here.
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include "DeviceIpc.h"
#include "CountryWire.h"
#include "DeviceProtocol.h"
#include "FirmwareStats.h"
#include "VideoFragments.h"
#include "StreamBudget.h"
#include "DeviceTiming.h"
#include "AudioRate.h"
#include "AudioPlayout.h"
#include "RecordWriter.h"
#include "AsyncUsb.h"
#include "ReceiverOwner.h"
#include "C5Recovery.h"
#include "C5UsbReset.h"
#include "PictureQueue.h"
#include "PictureCredits.h"
#include "frame_ack_retry.h"
#include "../tests/ClockedDisplay.h"
#include "../tests/FirmwareVideoConsumer.h"
#include "EncoderWatchdog.h"
#include "AccessoryHost.h"
#include "RawNfcScan.h"
#include "RawNfcWrite.h"
#include "StockCamera.h"
#include "IrProbeWire.h"
#include "common/record.h"
#include "common/bridge_record.h"
#include "common/video_profile.h"
#include "common/ima_adpcm.h"
#include "common/drh_record.h"
#include <filesystem>
#include <functional>
#include <fstream>
#include <iostream>
#include <thread>
#include <atomic>
#include <mutex>
#include <memory>
#include <vector>
#include <chrono>
#include <cstdio>
#include <syncstream>
#include <mmsystem.h>

namespace d=doubleshot::device;
namespace acc=doubleshot::accessory;
namespace ir=doubleshot::ir_probe;
using Bytes=std::vector<std::uint8_t>;
class Handle {
public:
    HANDLE value{};
    ~Handle(){if(value&&value!=INVALID_HANDLE_VALUE)CloseHandle(value);}
    void Reset(HANDLE h=nullptr){if(value&&value!=INVALID_HANDLE_VALUE)CloseHandle(value);value=h;}
};
bool WriteAll(HANDLE file,std::span<const std::uint8_t> bytes) {
    while(!bytes.empty()) {DWORD count{};if(!WriteFile(file,bytes.data(),DWORD(bytes.size()),&count,nullptr)||!count)return false;bytes=bytes.subspan(count);}
    return true;
}
class Encoder {
public:
    explicit Encoder(const std::filesystem::path& path,bool simulated=false) {
        SECURITY_ATTRIBUTES sa{sizeof(sa),nullptr,TRUE};HANDLE inRead{},inWrite{},outRead{},outWrite{};
        if(!CreatePipe(&inRead,&inWrite,&sa,0))throw std::runtime_error("encoder input pipe");
        childIn_.Reset(inRead);input_.Reset(inWrite);
        if(!CreatePipe(&outRead,&outWrite,&sa,0))throw std::runtime_error("encoder output pipe");
        output_.Reset(outRead);childOut_.Reset(outWrite);
        SetHandleInformation(input_.value,HANDLE_FLAG_INHERIT,0);SetHandleInformation(output_.value,HANDLE_FLAG_INHERIT,0);
        STARTUPINFOW si{sizeof(si)};si.dwFlags=STARTF_USESTDHANDLES|STARTF_USESHOWWINDOW;si.wShowWindow=SW_HIDE;
        si.hStdInput=childIn_.value;si.hStdOutput=childOut_.value;si.hStdError=GetStdHandle(STD_ERROR_HANDLE);
        PROCESS_INFORMATION pi{};auto args=L"\""+path.wstring()+L"\"";
        // The supported faster preset keeps the same custom DRH wire profile.
        std::vector<std::wstring> entries;
        auto* inherited=GetEnvironmentStringsW();
        if(!inherited)throw std::runtime_error("encoder environment");
        for(auto* entry=inherited;*entry;entry+=wcslen(entry)+1)
            if(_wcsnicmp(entry,L"TOFFEE_ENCODER_PRESET=",22)!=0&&_wcsnicmp(entry,L"TOFFEE_ENCODER_MODE=",20)!=0)entries.emplace_back(entry);
        FreeEnvironmentStringsW(inherited);
        const auto* testPreset=simulated?_wgetenv(L"DOUBLE_SHOT_TEST_ENCODER_PRESET"):nullptr;
        entries.emplace_back(std::wstring(L"TOFFEE_ENCODER_PRESET=")+(testPreset?testPreset:L"faster"));
        entries.emplace_back(L"TOFFEE_ENCODER_MODE=flat-detail-1800");
        std::sort(entries.begin(),entries.end(),[](const auto& a,const auto& b){return _wcsicmp(a.c_str(),b.c_str())<0;});
        std::vector<wchar_t> environment;
        for(const auto& entry:entries){environment.insert(environment.end(),entry.begin(),entry.end());environment.push_back(0);}
        environment.push_back(0);
        if(!CreateProcessW(path.c_str(),args.data(),nullptr,nullptr,TRUE,CREATE_NO_WINDOW|CREATE_UNICODE_ENVIRONMENT|ABOVE_NORMAL_PRIORITY_CLASS,environment.data(),path.parent_path().c_str(),&si,&pi))
            throw std::runtime_error("could not start compatible encoder");
        process_.Reset(pi.hProcess);CloseHandle(pi.hThread);childIn_.Reset();childOut_.Reset();
        PROCESS_POWER_THROTTLING_STATE power{};power.Version=PROCESS_POWER_THROTTLING_CURRENT_VERSION;power.ControlMask=PROCESS_POWER_THROTTLING_EXECUTION_SPEED;
        const bool powerApplied=SetProcessInformation(process_.value,ProcessPowerThrottling,&power,sizeof(power))!=FALSE;
        std::cerr<<"encoder_qos priority_class="<<GetPriorityClass(process_.value)<<" execution_speed_policy="<<powerApplied<<'\n';
        watchdog_=std::jthread([this](std::stop_token token){
            while(!token.stop_requested()) {
                const auto observed=busy_.load(std::memory_order_acquire);
                if(cancel_) {TerminateProcess(process_.value,2);return;}
                const auto now=d::Now();
                if(d::ClaimEncoderTimeout(busy_,observed,now)) {
                    timedOut_=true;
                    std::cerr<<"encoder watchdog timeout elapsed_us="<<now-observed<<'\n'<<std::flush;
                    TerminateProcess(process_.value,2);return;
                }
                std::this_thread::sleep_for(std::chrono::milliseconds(10));
            }
        });
    }
    ~Encoder(){cancel_=true;if(watchdog_.joinable())watchdog_.join();}
    Bytes Encode(std::span<const std::uint8_t> pixels,bool idr,unsigned qp) {
        busy_=d::Now();const std::uint8_t flags=std::uint8_t((qp<<1)|(idr?1:0));
        if(!WriteAll(input_.value,std::span(&flags,1))||!WriteAll(input_.value,pixels))Failure("encoder write failed");
        std::array<std::uint8_t,4> header{};Read(header);
        const auto size=d::Read32(header.data());if(!size||size>MAX_USB_PAYLOAD)throw std::runtime_error("encoded picture exceeds bridge memory budget");
        Bytes result(size);Read(result);busy_=0;return result;
    }
private:
    void Read(std::span<std::uint8_t> out) {
        while(!out.empty()) {
            DWORD available{};
            if(!PeekNamedPipe(output_.value,nullptr,0,nullptr,&available,nullptr))Failure("encoder ended early");
            if(!available){Sleep(1);continue;}
            DWORD count{};if(!ReadFile(output_.value,out.data(),std::min<DWORD>(available,DWORD(out.size())),&count,nullptr)||!count)
                Failure("encoder read failed");
            out=out.subspan(count);
        }
    }
    [[noreturn]] void Failure(const char* message) {
        const auto error=GetLastError();DWORD code=STILL_ACTIVE;
        GetExitCodeProcess(process_.value,&code);
        std::cerr<<message<<" helper_exit="<<code<<" watchdog="<<timedOut_.load()<<" win32="<<error<<'\n'<<std::flush;
        SetLastError(error);throw std::runtime_error(message);
    }
    Handle input_,output_,childIn_,childOut_,process_;
    std::atomic_uint64_t busy_{};std::atomic_bool cancel_{},timedOut_{};std::jthread watchdog_;
};
Bytes Convert(const std::vector<std::uint32_t>& rgb) {
    Bytes result(VIDEO_WIDTH*VIDEO_HEIGHT*3/2);const unsigned luma=VIDEO_WIDTH*VIDEO_HEIGHT;
    auto clamp=[](int value){return std::uint8_t(std::clamp(value,0,255));};
    for(unsigned y=0;y<VIDEO_HEIGHT;++y)for(unsigned x=0;x<VIDEO_WIDTH;++x){
        const auto p=rgb[y*VIDEO_WIDTH+x];const int r=(p>>16)&255,g=(p>>8)&255,b=p&255;
        result[y*VIDEO_WIDTH+x]=clamp(((66*r+129*g+25*b+128)>>8)+16);
        if(!(x&1)&&!(y&1)) {
            int rs=0,gs=0,bs=0;
            for(unsigned dy=0;dy<2;++dy)for(unsigned dx=0;dx<2;++dx){auto q=rgb[(y+dy)*VIDEO_WIDTH+x+dx];rs+=(q>>16)&255;gs+=(q>>8)&255;bs+=q&255;}
            rs/=4;gs/=4;bs/=4;const auto at=(y/2)*(VIDEO_WIDTH/2)+x/2;
            result[luma+at]=clamp(((-38*rs-74*gs+112*bs+128)>>8)+128);
            result[luma+luma/4+at]=clamp(((112*rs-94*gs-18*bs+128)>>8)+128);
        }
    }
    return result;
}
struct PictureJob {
    Bytes picture,reference;
    std::uint64_t stamp{},began{},encoded{},sourceSequence{};
    unsigned epoch{},qp{};bool native{},cached{};
};
class Bridge {
public:
    void CountrySelfTest(){
        const auto require=[](bool ok){if(!ok)throw std::runtime_error("Country worker integration failed");};
        const auto inject=[&](unsigned type,unsigned sequence,const auto& payload){
            Bytes wire(RECORD_HEADER_SIZE+payload.size());record_encode(wire.data(),"TVB1",uint8_t(type),sequence,payload.data(),payload.size());
            d::Decoder parser;parser.Feed(wire,[&](const auto& r){Feedback(r);});
        };
        std::array<uint8_t,8> hello{6,0,255,0,1,0,0,0};const std::array<uint8_t,4> state{1,0,0,0};
        inject(BRIDGE_HELLO,0,hello);inject(BRIDGE_STATE,0,state);
        ipc_.With([&](d::Shared& s){require(!(s.capabilities&d::CountryConfig));require(s.capabilities&d::Microphone);},10);
        hello[3]=1;inject(BRIDGE_HELLO,0,hello);inject(BRIDGE_STATE,0,state);
        ipc_.With([&](d::Shared& s){require(s.capabilities&d::CountryConfig);s.countryRequest=7;s.newCountryCode=ds_country_pack("IE");},10);
        std::array<uint8_t,8> response{1,0,'U','S',1,0,0,0};inject(DS_COUNTRY_RESPONSE,0,response);
        ipc_.With([&](d::Shared& s){require(!s.countryResult&&s.countryCode==ds_country_pack("US"));},10);
        response[1]=1;response[2]='I';response[3]='E';inject(DS_COUNTRY_RESPONSE,7,response);
        ipc_.With([&](d::Shared& s){require(!s.countryResult&&s.countryRestarting);},10);
        hello[4]=2;inject(BRIDGE_HELLO,0,hello);inject(BRIDGE_STATE,0,state);response[1]=0;inject(DS_COUNTRY_RESPONSE,0,response);
        ipc_.With([&](d::Shared& s){require(s.countryResult==7&&!s.countryError&&!s.countryRestarting&&s.countryConfigured);s.countryRequest=8;s.newCountryCode=ds_country_pack("GB");},10);
        response[1]=3;inject(DS_COUNTRY_RESPONSE,7,response);
        ipc_.With([&](d::Shared& s){require(s.countryResult==7);},10);
        inject(DS_COUNTRY_RESPONSE,8,response);
        ipc_.With([&](d::Shared& s){require(s.countryResult==8&&s.countryError==3);},10);
        const std::array<uint8_t,4> off{0,0,0,0};inject(BRIDGE_STATE,0,off);AccessoryTick();
        ipc_.With([&](d::Shared& s){require(s.countryStamp&&s.countryConfigured&&s.countryCode==ds_country_pack("IE"));},10);
        hello_=false;AccessoryTick();ipc_.With([&](d::Shared& s){require(!s.countryStamp&&!s.countryConfigured);},10);
        std::cout<<"PASS real worker country wire parser: capability gating, stale/wrong-country rejection, reboot confirmation, errors and saved country retained during healthy GamePad-off standby, invalidated only on adapter loss. No hardware.\n";
    }
    void NativeAccessorySelfTest(){
        unsigned checks{};const auto require=[&](bool ok){++checks;if(!ok)throw std::runtime_error("native worker check "+std::to_string(checks));};
        const auto inject=[&](unsigned type,std::span<const std::uint8_t> data){Feedback(d::Record{std::uint8_t(type),1,Bytes(data.begin(),data.end())});};
        const std::array<std::uint8_t,8> hello{6,0,0xff,7,1,0,0,0};const std::array<std::uint8_t,4> ready{1,0,0,0};inject(BRIDGE_HELLO,hello);inject(BRIDGE_STATE,ready);
        std::array<std::uint8_t,128> input{};input[80]=2;inject(BRIDGE_INPUT,input);
        require(ipc_.With([&](d::Shared& s){require((s.capabilities&(d::NativeIr|d::PhysicalNfc))==(d::NativeIr|d::PhysicalNfc));s.nfcRequest=1;},10));AccessoryTick();require(rawNfc_&&pendingRpc_);
        const auto reply=[&](acc::Op op,unsigned id,const Bytes& body){Bytes data(4+body.size());data[0]=std::uint8_t(op);std::copy(body.begin(),body.end(),data.begin()+4);std::array<std::uint8_t,256> fragment{};
            for(unsigned at=0;at<data.size();at+=acc::FragmentData){const auto n=acc::Fragment(fragment.data(),acc::Kind::Rpc,id,data.data(),unsigned(data.size()),at);inject(acc::FragmentRecord,std::span(fragment).first(n));}};
        const auto nfcReply=[&](const Bytes& body){require(pendingRpc_!=0);reply(acc::Op::Nfc,pendingRpc_,body);};
        nfcReply({0});inject(BRIDGE_INPUT,input);AccessoryTick();
        const auto receive=[&](std::span<const std::uint8_t> data){nfcReply({0});Sleep(25);AccessoryTick();Bytes result(515);acc::PutBe16(result.data()+1,unsigned(data.size()));std::copy(data.begin(),data.end(),result.begin()+3);nfcReply(result);AccessoryTick();};
        const std::array<std::uint8_t,8> version{0,4,4,2,1,0,0x11,3};receive(version);
        Bytes tag(532);for(unsigned i=0;i<tag.size();++i)tag[i]=std::uint8_t(i*13+7);tag[0]=4;tag[3]=0x88^tag[0]^tag[1]^tag[2];tag[8]=tag[4]^tag[5]^tag[6]^tag[7];
        for(unsigned part=0;part<5;++part)receive(std::span(tag).subspan(part*128,part<4?128:20));receive(std::span(tag).first(16));
        require(ipc_.With([&](d::Shared& s){require(s.nfcResult==0);},10));nfcReply({0});AccessoryTick();
        require(ipc_.With([&](d::Shared& s){require(s.nfcResult==1&&!s.nfcError&&s.nfcBytes==532&&std::equal(tag.begin(),tag.end(),s.physicalTag.begin()));
            const std::array<std::uint8_t,8> open{0,3,232,0,2,5,0,2};s.irRequest=1;s.irBytes=8;s.irLease=1;std::copy(open.begin(),open.end(),s.irCommand.begin());},10));AccessoryTick();require(nativeRpc_!=0);
        const auto stale=nativeRpc_;reply(acc::Op::Ir,nativeRpc_,{0});AccessoryTick();require(ipc_.With([&](d::Shared& s){require(s.irResult==1&&!s.irError&&s.irReplyBytes==1&&!s.irReply[0]&&!s.input[81]);s.irRequest=2;s.irBytes=1;s.irCommand[0]=2;},10));AccessoryTick();require(nativeRpc_!=0);
        reply(acc::Op::Ir,stale,{0});require(nativeRpc_!=0);Bytes noData(520);noData[0]=6;reply(acc::Op::Ir,nativeRpc_,noData);AccessoryTick();
        require(ipc_.With([&](d::Shared& s){require(s.irResult==2&&!s.irError&&s.irReplyBytes==520&&s.irReply[0]==6);s.irRequest=3;s.irBytes=1;s.irCommand[0]=3;s.irLease=0;},10));AccessoryTick();reply(acc::Op::Ir,nativeRpc_,{0});AccessoryTick();
        require(ipc_.With([&](d::Shared& s){require(s.irResult==3&&!s.irError&&s.irReplyBytes==1);s.nfcRequest=2;},10));AccessoryTick();
        require(ipc_.With([&](d::Shared& s){s.irRequest=4;s.irBytes=1;s.irCommand[0]=2;},10));AccessoryTick();require(ipc_.With([&](d::Shared& s){require(s.irResult==4&&s.irError==acc::Busy);},10));
        const std::array<std::uint8_t,4> lost{};inject(BRIDGE_STATE,lost);AccessoryTick();require(ipc_.With([&](d::Shared& s){require(!s.irLease&&s.nfcResult==2&&s.nfcError==acc::NotReady);},10));
        std::cout<<"PASS "<<checks<<" production worker native accessory checks: raw532byte IPC only after shutdown, no invented tail, capability negotiation, native IR replies/Busy/stale IDs and link-loss cleanup. Synthetic RF boundary.\n";
    }
    void PhysicalWriteSelfTest(){
        unsigned checks{};const auto require=[&](bool b){++checks;if(!b)throw std::runtime_error("physical write worker check "+std::to_string(checks));};
        const auto inject=[&](unsigned type,std::span<const std::uint8_t> data){Feedback(d::Record{std::uint8_t(type),1,Bytes(data.begin(),data.end())});};
        const std::array<std::uint8_t,8> hello{6,0,0xff,15,1,0,0,0};const std::array<std::uint8_t,4> ready{1,0,0,0};inject(BRIDGE_HELLO,hello);inject(BRIDGE_STATE,ready);
        doubleshot::physical_nfc::Tag before{},after{},rf{};for(unsigned i=0;i<before.size();++i)before[i]=std::uint8_t(i*13+7);
        before[0]=4;before[3]=0x88^before[0]^before[1]^before[2];before[8]=before[4]^before[5]^before[6]^before[7];after=rf=before;after[20]^=1;after[192]^=3;after[16]^=2;
        require(ipc_.With([&](d::Shared& s){require((s.capabilities&d::PhysicalNfcWrite)!=0);s.nfcWriteRequest=1;s.nfcWriteBefore=before;s.nfcWriteAfter=after;},10));
        Bytes command,pending;unsigned id{},writes{},shutdowns{};bool finalShutdownChecked=false;
        simulatedControlTap_=[&](unsigned type,std::span<const std::uint8_t> p){if((type==acc::ControlRecord||type==acc::ExtendedControlRecord)&&p.size()>=9&&p[1]==std::uint8_t(acc::Op::Nfc)){id=acc::Le32(p.data()+4);command.assign(p.begin()+8,p.end());}};
        const auto reply=[&](const Bytes& bytes){Bytes body(4+bytes.size());body[0]=std::uint8_t(acc::Op::Nfc);std::copy(bytes.begin(),bytes.end(),body.begin()+4);std::array<std::uint8_t,256> fragment{};
            for(unsigned at=0;at<body.size();at+=acc::FragmentData){const auto n=acc::Fragment(fragment.data(),acc::Kind::Rpc,id,body.data(),unsigned(body.size()),at);inject(acc::FragmentRecord,std::span(fragment).first(n));}};
        const auto pump=[&]{
            std::array<std::uint8_t,128> input{};input[80]=2;inject(BRIDGE_INPUT,input);AccessoryTick();
            if(command.empty()){Sleep(2);return;}
            const auto cmd=std::exchange(command,{});
            if(cmd[0]==0x0a){
                pending.clear();
                if(cmd[12]==0x60)pending={0,4,4,2,1,0,0x11,3};
                else if(cmd[12]==0x30)pending.assign(rf.begin(),rf.begin()+16);
                else if(cmd[12]==0x3a)pending.assign(rf.begin()+cmd[13]*4,rf.begin()+(cmd[14]+1)*4);
                else if(cmd[12]==0x1b)pending={0x80,0x80};
                else if(cmd[12]==0xa2){require(doubleshot::physical_nfc::WritablePage(cmd[13]));std::copy_n(cmd.begin()+14,4,rf.begin()+cmd[13]*4);++writes;pending={10};}
                else require(false);reply({0});
            }else if(cmd[0]==0x0b){Bytes result(3+pending.size());acc::PutBe16(result.data()+1,unsigned(pending.size()));std::copy(pending.begin(),pending.end(),result.begin()+3);reply(result);}
            else{if(cmd[0]==6){++shutdowns;if(shutdowns==2){require(ipc_.With([&](d::Shared& s){require(s.nfcWriteResult==0);},10));finalShutdownChecked=true;}}reply({0});}
            Sleep(25);
        };
        bool done=false;for(unsigned step=0;step<500&&!done;++step){pump();ipc_.With([&](d::Shared& s){done=s.nfcWriteResult==1;},10);}
        require(done&&rf==after&&writes==3&&shutdowns==2&&finalShutdownChecked);
        require(ipc_.With([&](d::Shared& s){require(!s.nfcWriteError&&s.nfcWritePages==3);s.nfcWriteRequest=2;s.nfcWriteBefore=after;s.nfcWriteAfter=before;},10));AccessoryTick();require(pendingRpc_!=0);
        require(ipc_.With([&](d::Shared& s){++s.nfcWriteCancel;s.irRequest=1;s.irBytes=1;s.irCommand[0]=2;},10));AccessoryTick();
        require(ipc_.With([&](d::Shared& s){require(s.irResult==1&&s.irError==acc::Busy);},10));
        reply({0});command.clear();done=false;
        for(unsigned step=0;step<500&&!done;++step){pump();ipc_.With([&](d::Shared& s){done=s.nfcWriteResult==2;},10);}
        require(done&&rf==after&&writes==3);require(ipc_.With([&](d::Shared& s){require(s.nfcWriteError);s.nfcWriteRequest=3;s.nfcWriteBefore=after;s.nfcWriteAfter=before;},10));AccessoryTick();
        const std::array<std::uint8_t,4> lost{};inject(BRIDGE_STATE,lost);AccessoryTick();require(ipc_.With([&](d::Shared& s){require(s.nfcWriteResult==3&&s.nfcWriteError==acc::NotReady);},10));
        simulatedControlTap_={};std::cout<<"PASS "<<checks<<" production worker physical-write checks: capability/IPC/RPC, fresh scan/auth/pages/readback, no success before shutdown, ordered cancellation, IR exclusion and link-loss failure. Synthetic RF only.\n";
    }
    void AccessorySelfTest(){
        auto require=[](bool ok){if(!ok)throw std::runtime_error("accessory worker integration check failed");};
        const auto inject=[&](unsigned type,unsigned sequence,std::span<const std::uint8_t> payload){
            Bytes wire(RECORD_HEADER_SIZE+payload.size());record_encode(wire.data(),"TVB1",std::uint8_t(type),sequence,payload.data(),payload.size());
            d::Decoder decoder;decoder.Feed(wire,[&](const auto& record){Feedback(record);});
        };
        std::array<std::uint8_t,8> hello{4,0,7,0,1,0,0,0};inject(BRIDGE_HELLO,0,hello);
        const std::array<std::uint8_t,4> ready{1,0,0,0};inject(BRIDGE_STATE,0,ready);
        require(ipc_.With([&](d::Shared& s){require((s.capabilities&(d::Microphone|d::PhysicalNfc|d::CameraEncoded))==(d::Microphone|d::PhysicalNfc|d::CameraEncoded));
            require(!(s.capabilities&(d::Camera|d::Infrared)));s.captureMask=3;s.nfcRequest=1;
        },10));AccessoryTick();
        const auto deliver=[&](acc::Kind kind,std::uint32_t id,const Bytes& bytes){
            std::array<std::uint8_t,256> fragment{};
            for(unsigned offset=0;offset<bytes.size();offset+=acc::FragmentData){
                const auto n=acc::Fragment(fragment.data(),kind,id,bytes.data(),unsigned(bytes.size()),offset);
                inject(acc::FragmentRecord,id,std::span(fragment).first(n));
            }
        };
        const auto reply=[&](const Bytes& body){Bytes rpc(4+body.size());rpc[0]=std::uint8_t(acc::Op::Nfc);
            std::copy(body.begin(),body.end(),rpc.begin()+4);deliver(acc::Kind::Rpc,pendingRpc_,rpc);
        };
        deliver(acc::Kind::Rpc,captureRpc_,Bytes{std::uint8_t(acc::Op::Capture),0,0,0});require(!captureLog_);
        reply({0});Sleep(110);AccessoryTick();reply({0});Sleep(110);AccessoryTick();
        Bytes tag(1008);tag[2]=2;tag[4]=7;tag[39]=1;tag[41]=0x86;tag[5]=tag[48]=4;tag[51]=0x8c;
        reply(tag);AccessoryTick();
        require(ipc_.With([&](d::Shared& s){require(s.nfcResult==0);},10));
        // Complete STOP after the first read, start a new request, then cancel
        // while its enable RPC is in flight. The old reply must not revive it.
        Sleep(110);AccessoryTick();reply({0});AccessoryTick();
        require(ipc_.With([&](d::Shared& s){require(s.nfcResult==1&&!s.nfcError&&s.physicalTag[0]==4);},10));
        require(ipc_.With([](d::Shared& s){s.nfcRequest=2;},10));AccessoryTick();
        const auto staleRpc=pendingRpc_;require(staleRpc!=0);
        require(ipc_.With([](d::Shared& s){++s.nfcCancelRequest;},10));AccessoryTick();
        const auto stopRpc=pendingRpc_;require(stopRpc!=0&&stopRpc!=staleRpc);
        Bytes stale{std::uint8_t(acc::Op::Nfc),0,0,0,0};deliver(acc::Kind::Rpc,staleRpc,stale);
        require(pendingRpc_==stopRpc);reply({0});AccessoryTick();
        reply({3});AccessoryTick();reply({0});AccessoryTick();
        require(ipc_.With([&](d::Shared& s){require(s.nfcResult==2&&s.nfcError==acc::NotReady&&s.nfcCancelled==s.nfcCancelRequest);},10));
        require(!scan_.Active());
        Bytes mic(520);mic[0]=0xd0;mic[2]=2;for(unsigned i=8;i<520;i+=2)acc::Put16(mic.data()+i,2000);
        deliver(acc::Kind::Mic,100,mic);require(ipc_.With([&](d::Shared& s){require(s.micWrite==1&&s.microphone[0].bytes==640);
            require(acc::Le16(s.microphone[0].data.data())==2000);},10));
        Bytes camera(20);camera[0]=0xf0;camera[2]=0x78;camera[3]=4;camera[7]=1;camera[16]=12;
        deliver(acc::Kind::Camera,101,camera);require(ipc_.With([&](d::Shared& s){require(s.cameraBytes==4&&s.cameraChunks==1&&s.cameraSequence==1);
            require(s.cameraCoded[0]==12&&!(s.capabilities&d::Camera));},10));
        ipc_.With([](d::Shared& s){s.captureMask=0;},10);AccessoryTick();deliver(acc::Kind::Mic,102,mic);
        require(ipc_.With([&](d::Shared& s){require(s.micRead==s.micWrite&&s.cameraBytes==0);},10));
        const std::array<std::uint8_t,4> lost{};inject(BRIDGE_STATE,0,lost);AccessoryTick();
        require(ipc_.With([&](d::Shared& s){require(s.cameraBytes==0);},10));
        hello[0]=3;hello[4]=2;inject(BRIDGE_HELLO,0,hello);inject(BRIDGE_STATE,0,ready);AccessoryTick();
        require(ipc_.With([&](d::Shared& s){require(!(s.capabilities&(d::PhysicalNfc|d::Microphone|d::CameraEncoded|d::Camera|d::Infrared)));},10));
        hello[0]=4;hello[2]=15;inject(BRIDGE_HELLO,0,hello);inject(BRIDGE_STATE,0,ready);
        require(ipc_.With([](d::Shared& s){s.reserved=ir::RequestBit|0x10000;},10));AccessoryTick();require(probeRpc_!=0);
        const auto irReply=[&](std::uint8_t code){Bytes body{3,0,0,0,code};deliver(acc::Kind::Rpc,probeRpc_,body);};
        irReply(0);Sleep(110);AccessoryTick();require(probeRpc_!=0);irReply(6);AccessoryTick();require(probeRpc_!=0);
        irReply(0);AccessoryTick();require(ipc_.With([&](d::Shared& s){require(s.reserved==0x10006&&(s.capabilities&d::IrReadOnlyProbe)&&!(s.capabilities&d::Infrared));},10));
        require(ipc_.With([](d::Shared& s){s.reserved=ir::RequestBit|0x20000;},10));inject(BRIDGE_STATE,0,lost);AccessoryTick();
        require(ipc_.With([&](d::Shared& s){require(s.reserved==(0x20000|acc::NotReady));},10));
        diagnosticCamera_=true;const std::array<std::uint8_t,4> coded{12,0,0,0};const unsigned end=4;
        for(unsigned i=0;i<5;++i)DumpCamera(coded.data(),unsigned(coded.size()),&end,1);
        require(diagnosticFrames_==3);
        unsigned files=0;for(const auto& file:std::filesystem::directory_iterator(diagnosticPath_))if(file.is_regular_file())++files;
        require(files==6);diagnosticCamera_=false;
        const std::string late="Not enough bridge memory for this picture";
        const auto lateBytes=std::span(reinterpret_cast<const std::uint8_t*>(late.data()),late.size());
        ready_=false;inject(BRIDGE_ERROR,0,lateBytes);
        ready_=true;bool activeError=false;
        try{inject(BRIDGE_ERROR,0,lateBytes);}catch(const std::runtime_error&){activeError=true;}
        require(activeError);ready_=false;
        sequence_=4;completed_=1;idr_=false;inject(BRIDGE_IDR_REQUEST,0,{});
        require(idr_.load()&&completed_.load()==1);sequence_=0;completed_=-1;
        hello[0]=6;inject(BRIDGE_HELLO,0,hello);inject(BRIDGE_STATE,0,ready);started_=true;sequence_=12;completed_=10;
        inject(BRIDGE_FRAME_DONE,9,{});require(completed_==10);
        inject(BRIDGE_FRAME_DONE,11,{});inject(BRIDGE_FRAME_DONE,11,{});inject(BRIDGE_FRAME_DONE,13,{});require(completed_==11);
        started_=false;completed_=10;inject(BRIDGE_FRAME_DONE,11,{});require(completed_==10);
        completed_=0;std::thread older([&]{for(unsigned i=1;i<10000;i+=2)AdvanceCredit(i);});
        std::thread newer([&]{for(unsigned i=2;i<10000;i+=2)AdvanceCredit(i);});older.join();newer.join();require(completed_==9999);
        sequence_=0;completed_=-1;
        std::cout<<"PASS accessory worker integration: CRC-framed HELLO/capabilities, fragmented NFC read, mic/camera IPC, bounded IR diagnostics, late disconnected-picture recovery and strict active errors; synthetic, no radio.\n";
    }
    Bridge(d::Ipc& ipc,const std::wstring& port,const std::filesystem::path& encoder,bool simulate):ipc_(ipc),simulate_(simulate),encoder_(encoder,simulate) {
        wchar_t fixture[2]{};fixtureCamera_=simulate_&&GetEnvironmentVariableW(L"DOUBLE_SHOT_CAMERA_ANNEXB_CHECK",fixture,2)==1&&fixture[0]==L'1';
        if(simulate_){wchar_t rate[16]{};if(GetEnvironmentVariableW(L"DOUBLE_SHOT_TEST_USB_RATE",rate,16))testUsbRate_=std::clamp<unsigned>(std::stoul(rate),100000,1000000);
            testLegacyBudget_=GetEnvironmentVariableW(L"DOUBLE_SHOT_TEST_LEGACY_BUDGET",nullptr,0)!=0;
            testDropAck_=GetEnvironmentVariableW(L"DOUBLE_SHOT_TEST_DROP_ACK_ONCE",nullptr,0)!=0;
            testRetryAcks_=GetEnvironmentVariableW(L"DOUBLE_SHOT_TEST_LEGACY_ACKS",nullptr,0)==0;
            testIdrRequest_=GetEnvironmentVariableW(L"DOUBLE_SHOT_TEST_IDR_DURING_SEND",nullptr,0)!=0;
            testOldCancellation_=GetEnvironmentVariableW(L"DOUBLE_SHOT_TEST_OLD_CANCEL_RECOVERY",nullptr,0)!=0;
            testDeviceClock_=GetEnvironmentVariableW(L"DOUBLE_SHOT_TEST_DEVICE_CLOCK",nullptr,0)!=0;
            testSingleCredit_=GetEnvironmentVariableW(L"DOUBLE_SHOT_TEST_SINGLE_CREDIT",nullptr,0)!=0;
            fragmented_=GetEnvironmentVariableW(L"DOUBLE_SHOT_TEST_FRAGMENTED",nullptr,0)!=0;
            if(const auto* capture=_wgetenv(L"DOUBLE_SHOT_TEST_CAPTURE_DIR");capture&&*capture){
                std::filesystem::create_directories(capture);
                testRecords_.open(std::filesystem::path(capture)/L"pictures.drh",std::ios::binary);
                testSamples_.open(std::filesystem::path(capture)/L"source-samples.y",std::ios::binary);
                testTimes_.open(std::filesystem::path(capture)/L"timings.csv");
                testDisplay_.open(std::filesystem::path(capture)/L"display-model.csv");testDisplay_<<"sequence,slot_us\n";
                testTimes_<<"index,source_us,encoded_us,sent_us,bytes,qp_request,native,cached,encode_begin_us,send_begin_us,queue_wait_us,usb_service_us\n";
                if(!testRecords_||!testSamples_)throw std::runtime_error("Could not open private video evidence");
            }
            simulatedAssembly_.context=this;
            simulatedAssembly_.reserve=[](void* p,uint32_t,uint32_t n,void** lease){auto& b=*static_cast<Bridge*>(p);b.simulatedPicture_.resize(n);*lease=&b;return b.simulatedPicture_.data();};
            simulatedAssembly_.cancel=[](void*,void*){};
            simulatedAssembly_.commit=[](void* p,void*,uint32_t crc){auto& b=*static_cast<Bridge*>(p);
                if(d::Crc(b.simulatedPicture_)!=crc)throw std::runtime_error("Invalid reassembled simulated CRC");
                b.AcceptSimulatedPicture(b.simulatedAssembly_.sequence,b.simulatedPicture_);};
        }
        wchar_t diagnostic[2]{};diagnosticCamera_=!simulate_&&GetEnvironmentVariableW(L"DOUBLE_SHOT_GAMEPAD_CAMERA_DIAGNOSTIC",diagnostic,2)==1&&diagnostic[0]==L'1';
        diagnosticPath_=encoder.parent_path()/L"camera-diagnostics"/(L"session-"+std::to_wstring(GetCurrentProcessId())+L"-"+std::to_wstring(d::Now()));
        if(!simulate_){
            if(port.size()<4||port.size()>8||!port.starts_with(L"COM")||port.find_first_not_of(L"0123456789",3)!=std::wstring::npos)
                throw std::runtime_error("Select a COM port for the native ESP32-C5 USB interface");
            serial_.Reset(CreateFileW((L"\\\\.\\"+port).c_str(),GENERIC_READ|GENERIC_WRITE,0,nullptr,OPEN_EXISTING,FILE_FLAG_OVERLAPPED,nullptr));
            if(serial_.value==INVALID_HANDLE_VALUE)throw std::runtime_error("Could not open selected serial port");
            DCB config{sizeof(config)};if(!GetCommState(serial_.value,&config))throw std::runtime_error("serial state");
            config.BaudRate=921600;config.ByteSize=8;config.Parity=NOPARITY;config.StopBits=ONESTOPBIT;
            config.fDtrControl=DTR_CONTROL_ENABLE;config.fRtsControl=RTS_CONTROL_DISABLE;
            if(!SetCommState(serial_.value,&config))throw std::runtime_error("serial configuration");
            COMMTIMEOUTS timeouts{};timeouts.ReadIntervalTimeout=MAXDWORD;timeouts.ReadTotalTimeoutMultiplier=MAXDWORD;
            timeouts.ReadTotalTimeoutConstant=20;timeouts.WriteTotalTimeoutConstant=1000;
            if(!SetCommTimeouts(serial_.value,&timeouts))throw std::runtime_error("serial timeouts");
            const auto traceDirectory=encoder.parent_path()/L"GamePad-telemetry";
            std::error_code traceError;std::filesystem::create_directories(traceDirectory,traceError);
            if(!traceError){
                const auto path=traceDirectory/(L"frames-"+std::to_wstring(GetCurrentProcessId())+L"-"+std::to_wstring(d::Now())+L".csv");
                hardwareTimes_.open(path);
                if(hardwareTimes_){hardwareTimes_<<"stream,wire_sequence,source_sequence,source_us,encode_begin_us,encoded_us,send_begin_us,sent_us,picture_bytes,qp_request,native_i420,cached,in_flight\n";std::cerr<<"frame telemetry="<<path.string()<<'\n';}
            }
        }
        ipc_.With([&](d::Shared& s){d::Status(s,simulate_?d::State::Simulated:d::State::PortOpen,simulate_?"SIMULATED dongle - no radio connection":"USB open; waiting for authenticated GamePad readiness");},100);
    }
    int Run(unsigned seconds,const d::ReceiverOwner* owner=nullptr) {
        const auto start=d::Now();
        std::cerr<<"bridge build=PRIVATE-C5-RECOVERY-20261211.33 start pid="<<GetCurrentProcessId()<<" simulate="<<simulate_<<" seconds="<<seconds<<" encoder_mode=flat-detail-1800 usb_write_mode=packet60_record_fence usb_write_max=60 usb_depth=8 video_piece=768 encoded_queue=1 picture_window_max=2 audio_prime_ms=30 independent_accessories=1\n"<<std::flush;
        auto error=[this](const char* text){std::cerr<<"bridge fault: "<<text<<" last_win32_error="<<GetLastError()<<'\n'<<std::flush;failed_=true;ipc_.With([&](d::Shared& s){d::Status(s,d::State::Fault,text);},50);};
        std::jthread reader([&](std::stop_token token){try{
            SetThreadPriority(GetCurrentThread(),THREAD_PRIORITY_ABOVE_NORMAL);
            std::array<std::uint8_t,4096> bytes{};d::Decoder decoder;d::FirmwareStats stats;
            while(!token.stop_requested()&&!stop_) {
                if(simulate_){
                    if(fixtureCamera_)accessoryCaps_=acc::CapCameraEncoded;firmwareVersion_=6;hello_=ready_=true;
                    if(testRetryAcks_){
                        FrameAckRetry::Ticket ticket;bool due=false;
                        {std::lock_guard guard(simulatedCreditLock_);AdvanceSimulatedDisplay();due=simulatedCredit_.Take(d::Now(),ticket);}
                        if(due){
                            if(testDropAck_&&!testAckInjected_&&ticket.sequence>=2){testAckInjected_=true;std::osyncstream(std::cout)<<"test dropped frame acknowledgement sequence="<<ticket.sequence<<'\n';}
                            else{if(ticket.retry)++simulatedAckRetries_;Feedback(d::Record{BRIDGE_FRAME_DONE,ticket.sequence,{}});}
                        }
                    }else{
                        if(testDropAck_&&!testAckInjected_&&sequence_.load()>=3){testAckInjected_=true;testAckUntil_=d::Now()+1'500'000;}
                        if(!testAckUntil_||d::Now()>=testAckUntil_)AdvanceCredit(std::int64_t(sequence_.load())-1);
                    }
                    Sleep(testDeviceClock_?1:5);continue;
                }
                DWORD read{};const auto readError=usbReader_.Read(serial_.value,bytes,read,stop_);
                if(readError){if(stop_)break;SetLastError(readError);throw std::runtime_error("USB read failed");}
                if(read)decoder.Feed(std::span(bytes).first(read),[&](const d::Record& r){Feedback(r);},[&](auto noise){
                    stats.Feed(noise,[](const auto& text){std::osyncstream(std::cout)<<"firmware "<<text<<'\n';});
                });else Sleep(1);
            }
        }catch(const std::exception& e){error(e.what());stop_=true;}});
        // Accessory RPC/assembly and rumble must never hold the PCM deadline.
        std::jthread controls([&](std::stop_token token){try{
            unsigned lastRumble=~0u;std::uint64_t nextRumble=0;
            while(!token.stop_requested()&&!stop_){
                // Monitor independently of the read operation: a stale USB
                // handle can leave an overlapped read pending indefinitely.
                // An off GamePad still has the C5's HELLO/state heartbeat.
                if(!simulate_){
                    const auto received=std::max(start,lastRx_.load()),now=d::Now();
                    if(hello_&&now-received>3'000'000){ready_=false;started_=false;awaitingReady_=false;hello_=false;RequireIdr();ipc_.With([](d::Shared& s){s.inputStamp=0;s.capabilities&=~d::AdapterIdentified;d::Status(s,d::State::Lost,"USB feedback lost; reconnecting adapter automatically");},10);}
                    if(now-received>d::C5FeedbackTimeoutUs){feedbackTimedOut_=true;throw std::runtime_error("USB firmware feedback timed out; requesting C5 recovery");}
                }
                AccessoryTick();unsigned rumble=0;
                ipc_.With([&](d::Shared& s){rumble=s.rumble?s.rumbleStrength:0;},1);
                if(started_&&ready_&&(rumble!=lastRumble||d::Now()>=nextRumble)){
                    std::array<std::uint8_t,4> duration{};
                    record_put_u32(duration.data(),rumble?std::clamp(rumble*2u,10u,200u):0u);
                    Send(VIBRATE,0,duration);lastRumble=rumble;nextRumble=d::Now()+200000;
                }
                Sleep(5);
            }
        }catch(const std::exception& e){error(e.what());stop_=true;}});
        std::jthread audio([&](std::stop_token token){try{
            SetThreadPriority(GetCurrentThread(),THREAD_PRIORITY_HIGHEST);
            d::AudioPlayout playout;d::AudioRate resampler;adpcm_channel_t states[2]{};
            unsigned audioSeq=0,audioEpoch=0;std::uint64_t nextWire=0,lastPcm=0,lastGrace=0;
            bool producerActive=false;unsigned producerEpoch=0;
            while(!token.stop_requested()&&!stop_) {
                bool terminate=false;Bytes source;
                const bool readPcm=ipc_.With([&](d::Shared& s){
                    terminate=s.stop;producerActive=s.audioActive!=0;producerEpoch=s.audioEpoch;
                    while(s.audioRead!=s.audioWrite){
                        auto& chunk=s.audio[s.audioRead++%d::AudioSlots];
                        if(chunk.bytes<=d::AudioBytes&&chunk.bytes%4==0&&d::Now()-chunk.stamp<60'000){
                            source.insert(source.end(),chunk.data.begin(),chunk.data.begin()+chunk.bytes);
                            lastPcm=chunk.stamp;
                        }
                    }
                },2);
                // A busy IPC mutex means no new observation, not that the title
                // ended. Preserve the producer lifetime and buffered PCM.
                const bool active=producerActive;const auto epoch=producerEpoch;
                if(terminate){stop_=true;break;}
                if(epoch!=audioEpoch||!active){playout.Reset();resampler.Reset();audioEpoch=epoch;}
                playout.LowLatency(fragmented_);
                const auto converted=resampler.Convert(source);playout.Push(converted);
                playoutDrops_=playout.Drops();playoutUnderruns_=playout.Underruns();
                if(started_&&ready_) {
                    if(!nextWire)nextWire=d::Now();
                    const auto now=d::Now();
                    // Maintain the C5's 10ms speaker clock even while no title
                    // is producing PCM, or while its bounded reserve primes.
                    // Active starvation still calls Take and records an underrun.
                    if(now>=nextWire){
                        // The C5 already has a short speaker reserve. Let a
                        // slightly late PCM packet use up to8ms of that reserve
                        // before replacing valid audio with an underrun ramp.
                        // Refresh IPC on every pass; longer starvation is still
                        // counted and concealed by the existing ramp/re-prime.
                        if(active&&playout.NextDue()&&playout.QueuedBytes()<d::AudioPlayout::BlockBytes&&now<nextWire+8'000){
                            if(lastGrace!=nextWire){lastGrace=nextWire;++lateAudioWaits_;}
                            nextAudioDue_=nextWire;Sleep(1);continue;
                        }
                        d::AudioPlayout::Block block{};
                        const auto underBefore=playout.Underruns(),queuedBefore=playout.QueuedBytes();
                        if(!active)++idleAudioBlocks_;
                        else if(!playout.Take(nextWire,block))++primingAudioBlocks_;
                        if(playout.Underruns()!=underBefore)std::osyncstream(std::cout)<<"audio_starvation at_us="<<now<<" queued_bytes="<<queuedBefore<<" pcm_age_us="<<(lastPcm?now-lastPcm:0)<<" ipc_read="<<readPcm<<" source_bytes="<<source.size()<<'\n';
                        std::array<std::uint8_t,ADPCM_BLOCK_BYTES> encoded{};
                        if(std::any_of(block.begin(),block.end(),[](auto b){return b!=0;}))++audioNonzero_;
                        adpcm_encode_block(states,block.data(),encoded.data());
                        Send(AUDIO_DATA_ADPCM,audioSeq++,encoded);++audioCount_;
                        nextWire+=10'000;if(d::Now()>nextWire+20'000)nextWire=d::Now()+10'000;
                    }
                    nextAudioDue_=nextWire;
                }else{playout.Reset();nextAudioDue_=0;nextWire=0;states[0]=states[1]={};resampler.Reset();}
                if(started_&&ready_&&nextWire&&d::Now()>=nextWire)continue;
                Sleep(1);
            }
        }catch(const std::exception& e){error(e.what());stop_=true;}});
        std::uint64_t previous=0;std::atomic_uint64_t lastPicture{};
        unsigned videoRestarts=0;std::atomic_uint cachedPictures{},discardedPictures{},overlappedEncodes{};
        std::vector<std::uint32_t> pixels(d::Pixels);Bytes nativeYuv(d::I420Bytes);d::StreamBudget budget;std::mutex budgetLock;
        d::PictureQueue<PictureJob> pending;std::atomic_bool sending{};unsigned observedEpoch=epoch_;
        std::atomic_uint outstanding{};d::PictureCredits credits;
        std::jthread transmitter([&](std::stop_token token){try{
            std::uint64_t previousSource=0,previousFreshSent=0,gapSum=0,gapMax=0,sourceGapMax=0,queueMax=0;
            unsigned intervals=0,longGaps=0,pacingStream=0;bool previousNative=false;
            while(!token.stop_requested()&&!stop_){
                std::unique_lock streamGuard(streamLock_);
                credits.Retire(completed_);outstanding=credits.Count();
                if(!ready_||!started_){credits.Reset();outstanding=0;streamGuard.unlock();Sleep(1);continue;}
                if(pacingStream!=streamSerial_){previousSource=previousFreshSent=previousSent_=gapSum=gapMax=sourceGapMax=queueMax=0;intervals=longGaps=0;pacingStream=streamSerial_;}
                const unsigned window=firmwareVersion_>=6&&!testSingleCredit_?2:1;
                auto job=pending.TakeIf([&](const PictureJob& job){return credits.CanSend(unsigned(job.picture.size()),window);});if(!job){streamGuard.unlock();Sleep(1);continue;}
                if(job->epoch!=epoch_){++discardedPictures;continue;}
                sending=true;
                const auto seq=sequence_.fetch_add(1);
                credits.Sent(seq,unsigned(job->picture.size()));outstanding=credits.Count();
                const auto sendBegin=d::Now(),queueWait=sendBegin-job->encoded;
                if(!Send(VIDEO_FRAME,seq,job->picture)){credits.CancelNewest(seq);outstanding=credits.Count();sending=false;if(!stop_)RequireIdr();++discardedPictures;continue;}
                const auto sentAt=d::Now(),transportUs=sentAt-sendBegin;
                if(hardwareTimes_)hardwareTimes_<<streamSerial_<<','<<seq<<','<<job->sourceSequence<<','<<job->stamp<<','<<job->began<<','<<job->encoded<<','<<sendBegin<<','<<sentAt<<','<<job->picture.size()<<','<<job->qp<<','<<job->native<<','<<job->cached<<','<<credits.Count()<<'\n';
                if(!job->cached&&previousSource&&job->native==previousNative){
                    const auto gap=sentAt-previousFreshSent;gapSum+=gap;gapMax=std::max(gapMax,gap);
                    if(job->stamp>=previousSource)sourceGapMax=std::max(sourceGapMax,job->stamp-previousSource);else ++sourceStampRegressions_;
                    queueMax=std::max(queueMax,queueWait);longGaps+=gap>25000;
                    if(++intervals==60){
                        std::osyncstream(std::cout)<<"PC_HOST_PACING: intervals="<<intervals<<" average_us="<<gapSum/intervals<<" max_us="<<gapMax<<" over_25ms="<<longGaps<<" source_gap_max_us="<<sourceGapMax<<" queue_max_us="<<queueMax<<'\n';
                        gapSum=gapMax=sourceGapMax=queueMax=0;intervals=longGaps=0;
                    }
                }
                if(!job->cached){previousSource=job->stamp;previousFreshSent=sentAt;previousNative=job->native;}
                if(testRecords_.is_open()){
                    const std::uint32_t size=unsigned(job->picture.size());testRecords_.write(reinterpret_cast<const char*>(&size),4);
                    testRecords_.write(reinterpret_cast<const char*>(job->picture.data()),job->picture.size());
                    if(frames_%30==0)for(unsigned y=0;y<d::Height;++y)testSamples_.write(reinterpret_cast<const char*>(job->reference.data()+y*d::Width),854);
                }
                ++frames_;if(job->cached)++cachedPictures;
                if(testTimes_.is_open())testTimes_<<frames_-1<<','<<job->stamp<<','<<job->encoded<<','<<sentAt<<','<<job->picture.size()<<','<<job->qp<<','<<job->native<<','<<job->cached<<','<<job->began<<','<<sendBegin<<','<<queueWait<<','<<transportUs<<'\n';
                lastPicture=sentAt;
                if(!testLegacyBudget_&&(!simulate_||testUsbRate_)){std::lock_guard guard(budgetLock);budget.Observe(unsigned(job->picture.size()),transportUs,sentAt);}
                ipc_.With([&](d::Shared& shared){d::Status(shared,simulate_?d::State::Simulated:d::State::Streaming,
                    simulate_?"SIMULATED: encoded GamePad pictures validated offline":"Press HOME for Wii U Menu, Hold 3 second for DoubleShot");},2);
                if(frames_==1||frames_%30==0)std::osyncstream(std::cout)<<"encoded="<<frames_<<" bytes="<<job->picture.size()<<" encode_us="<<job->encoded-job->began
                    <<" usb_send_us="<<transportUs<<" queue_wait_us="<<queueWait<<" send_gap_us="<<(previousSent_?sentAt-previousSent_:0)<<" in_flight="<<credits.Count()<<" wire_sequence="<<seq<<" stream="<<streamSerial_<<" qp_request="<<job->qp<<" native_i420="<<job->native<<" cached="<<job->cached<<" detail=1 fragmented="<<fragmented_<<" audio="<<audioCount_
                    <<" audio_drops="<<playoutDrops_<<" audio_underruns="<<playoutUnderruns_<<" audio_send_max_us="<<audioSendMax_<<" audio_gap_max_us="<<audioGapMax_<<" audio_idle_blocks="<<idleAudioBlocks_<<" audio_priming_blocks="<<primingAudioBlocks_<<" audio_late_waits="<<lateAudioWaits_<<'\n';
                previousSent_=sentAt;sending=false;
            }
        }catch(const std::exception& e){sending=false;error(e.what());stop_=true;}});
        try{
            while(!stop_&&(!seconds||d::Now()-start<std::uint64_t(seconds)*1000000)){
                if(owner&&owner->Exited()){
                    std::cerr<<"receiver exited; releasing GamePad adapter\n"<<std::flush;
                    break;
                }
                if(observedEpoch!=epoch_){pending.Clear();observedEpoch=epoch_;idr_=true;}
                bool terminate=false,have=false,pair=false,native=false,cached=false;unsigned pairCode=0;std::uint64_t stamp=0;
                const bool room=pending.Available();
                ipc_.With([&](d::Shared& shared){
                    terminate=shared.stop;shared.workerHeartbeat=d::Now();shared.wireFrames=frames_;shared.wireAudio=audioCount_;
                    if(hello_&&shared.pairRequest!=shared.pairHandled){pair=true;pairCode=shared.newPairCode;shared.pairHandled=shared.pairRequest;}
                    // Native sources/menu publication already run at <=59.94 Hz.
                    // Follow their arrivals at nominal speed instead of imposing
                    // a second clock phase that can add almost a full frame.
                    if(room&&hello_&&ready_&&shared.frameSequence!=previous&&shared.frameWidth==d::Width&&shared.frameHeight==d::Height){
                        previous=shared.frameSequence;stamp=shared.frameStamp;native=shared.frameFormat==1;
                        if(native)std::memcpy(nativeYuv.data(),shared.pixels.data(),nativeYuv.size());else std::copy(shared.pixels.begin(),shared.pixels.end(),pixels.begin());
                        shared.frameConsumed=unsigned(previous);have=true;
                    }
                },2);
                if(terminate)break;
                unsigned regionRequest=0,regionCode=0;
                ipc_.With([&](d::Shared& s){if(countryCap_&&s.countryRequest!=s.countryResult){regionRequest=s.countryRequest;regionCode=s.newCountryCode;}},2);
                if(regionRequest && (regionRequest!=countrySent_ || d::Now()-countrySentAt_>=1'000'000)){
                    if(regionRequest!=countrySent_){countrySent_=regionRequest;countryTries_=0;}
                    if(++countryTries_>8){ipc_.With([&](d::Shared& s){s.countryResult=regionRequest;s.countryError=4;},10);}
                    else {const std::array<std::uint8_t,8> p{1,1,std::uint8_t(regionCode),std::uint8_t(regionCode>>8),'D','S','R','G'};
                        Send(DS_COUNTRY_REQUEST,regionRequest,p);countrySentAt_=d::Now();}
                }
                if(!have&&room&&!sending&&started_&&lastPicture&&(d::Now()-lastPicture>=200'000||idr_.load())){have=native=cached=true;stamp=d::Now();}
                if(started_&&lastPicture&&!sending&&outstanding&&d::Now()-lastPicture>1'000'000){
                    std::cerr<<"video frame acknowledgement stalled; restarting stream with a fresh IDR\n"<<std::flush;
                    started_=false;RequireIdr();pending.Clear();lastPicture=0;++videoRestarts;
                }
                if(pair&&!simulate_){std::array<std::uint8_t,PAIR_RESET_BYTES> payload{};record_put_u32(payload.data(),PAIR_RESET_MAGIC);payload[4]=std::uint8_t(pairCode);Send(PAIR_RESET,0,payload);Sleep(200);break;}
                if(!ready_||!hello_){Sleep(2);continue;}
                if(!started_){
                    std::unique_lock streamGuard(streamLock_);
                    if(!ready_||!hello_||stop_)continue;
                    Bytes payload(32);std::memcpy(payload.data(),"TOFFEE-DRH-LOOP",15);
                    record_put_u32(payload.data()+16,VIDEO_WIDTH);record_put_u32(payload.data()+20,VIDEO_HEIGHT);
                    record_put_u32(payload.data()+24,60);record_put_u32(payload.data()+28,0xffffffff);
                    // The protocol-6 consumer resets its contiguous wire IDs at
                    // BEGIN. STREAM_READY is the ordered feedback barrier: old
                    // completion records are ignored while started_ is false.
                    // Holding streamLock_ prevents any old sender from reserving
                    // or writing an ID across this reset.
                    pending.Clear();credits.Reset();outstanding=0;sequence_=0;completed_=-1;
                    awaitingReady_=true;++streamSerial_;
                    {std::lock_guard guard(simulatedCreditLock_);simulatedCredit_.Reset();simulatedDisplay_.Reset(d::Now());}
                    std::cerr<<"sending stream begin profile="<<VIDEO_STREAM_PROFILE<<" stream="<<streamSerial_<<" wire_sequence=0\n"<<std::flush;Send(STREAM_BEGIN,VIDEO_STREAM_PROFILE,payload);
                    if(simulate_)Feedback(d::Record{BRIDGE_STREAM_READY,VIDEO_STREAM_PROFILE,{}});
                    const auto deadline=d::Now()+3'000'000;while(!started_&&!stop_&&hello_&&ready_&&d::Now()<deadline)Sleep(1);
                    if(!started_){
                        if(stop_||!hello_||!ready_){awaitingReady_=false;pending.Clear();lastPicture=0;continue;}
                        throw std::runtime_error("firmware did not acknowledge stream begin");
                    }
                    RequireIdr();observedEpoch=epoch_;pending.Clear();
                }
                if(!have||d::Now()-stamp>100000||!pending.Available()){Sleep(1);continue;}
                const unsigned jobEpoch=epoch_;const bool idr=idr_.exchange(false);
                if(!native)nativeYuv=Convert(pixels);const auto at=d::Now();unsigned qp;
                {std::lock_guard guard(budgetLock);qp=testLegacyBudget_?32:budget.Qp();}
                if(sending)++overlappedEncodes;
                auto picture=encoder_.Encode(nativeYuv,idr,qp);const auto encodedAt=d::Now();
                if(!ready_||!started_||jobEpoch!=epoch_){RequireIdr();++discardedPictures;continue;}
                drh_picture_t parsed{};if(drh_parse_picture(picture.data(),picture.size(),&parsed,nullptr)!=DRH_RECORD_OK)throw std::runtime_error("encoder returned invalid GamePad picture");
                PictureJob job{std::move(picture),testRecords_.is_open()?nativeYuv:Bytes{},stamp,at,encodedAt,previous,jobEpoch,qp,native,cached};
                if(!pending.Push(std::move(job)))throw std::logic_error("encoded lookahead queue exceeded one picture");
            }
        }catch(const std::exception& e){error(e.what());stop_=true;}
        stop_=true;transmitter.request_stop();reader.request_stop();audio.request_stop();controls.request_stop();transmitter.join();reader.join();audio.join();controls.join();pending.Clear();
        std::cout<<"pipeline overlap_encodes="<<overlappedEncodes<<" discarded_encoded="<<discardedPictures<<" max_encoded_pending=1 picture_window_peak="<<credits.Peak()<<" usb_peak_pending="<<usbWriter_.peak_pending<<" usb_write_calls="<<usbWriter_.write_calls<<" ack_retries="<<simulatedAckRetries_<<" stream_begins="<<streamSerial_<<" idr_requests="<<idrRequests_<<" source_stamp_regressions="<<sourceStampRegressions_<<'\n'<<std::flush;
        if(accessoryCaps_&ir::Capability){try{const std::uint8_t close=3;IrControl(&close,1);}catch(...){}}
        if(accessoryCaps_){try{const std::uint8_t zero=0;Control(acc::Op::Capture,&zero,1);
            if(accessoryCaps_&acc::CapNfcRead){const std::uint8_t stop=6;Control(acc::Op::Nfc,&stop,1);}
        }catch(...){}}
        if(started_){try{std::array<std::uint8_t,4> off{};
            Send(VIBRATE,0,off);Send(STREAM_END,sequence_,{});}catch(...){}}
        ipc_.With([](d::Shared& s){s.inputStamp=0;s.rumble=0;if(s.state!=d::State::Fault)d::Status(s,d::State::Waiting,"Bridge stopped; pairing retained");},100);
        std::cerr<<"bridge finish failed="<<failed_<<" elapsed_us="<<d::Now()-start<<" hello="<<hello_<<" ready="<<ready_<<" started="<<started_<<'\n'<<std::flush;
        std::cout<<"completed frames="<<frames_<<" audio="<<audioCount_<<" simulated="<<simulate_<<" audio_nonzero="<<audioNonzero_<<'\n'<<std::flush;
        std::cout<<"transport fragmented="<<fragmented_<<" validated_pictures="<<simulatedPictures_<<" audio_send_max_us="<<audioSendMax_<<" audio_gap_max_us="<<audioGapMax_<<" audio_drops="<<playoutDrops_<<" audio_underruns="<<playoutUnderruns_<<" video_restarts="<<videoRestarts<<" cached_pictures="<<cachedPictures<<'\n'<<std::flush;
        if(simulate_)std::cout<<"actual_firmware_consumer frames="<<doubleshot::firmware_fixture::submitted<<" errors="<<doubleshot::firmware_fixture::errors<<" begins="<<doubleshot::firmware_fixture::begins<<'\n'<<std::flush;
        return feedbackTimedOut_?d::C5FeedbackTimeoutExit:failed_?1:0;
    }
    int RecoverC5(const d::ReceiverOwner* owner=nullptr){
        const auto closing=[&]()noexcept{
            try{
                if(owner&&owner->Exited())return true;
                bool stopped=true;ipc_.With([&](d::Shared& s){stopped=s.stop!=0;},20);return stopped;
            }catch(...){return true;}
        };
        if(simulate_||closing())return d::C5FeedbackTimeoutExit;
        // Run has joined all four I/O threads; this is still the exact serial
        // handle opened for the selected adapter, with exclusive USB ownership.
        ipc_.With([](d::Shared& s){s.inputStamp=0;s.capabilities&=~d::AdapterIdentified;
            d::Status(s,d::State::Lost,"Restarting unresponsive C5; pairing and settings retained");},100);
        const auto result=d::NormalC5Reset(serial_.value,closing);
        std::cerr<<"c5_recovery normal_usb_reset=1 result="<<result<<" pairing_erased=0 settings_erased=0 firmware_written=0\n"<<std::flush;
        return result==ERROR_SUCCESS?d::C5ResetAttemptedExit:d::C5ResetFailedExit;
    }
private:
    void AcceptSimulatedPicture(unsigned sequence,std::span<const std::uint8_t> picture){
        if(!doubleshot::firmware_fixture::Picture(sequence,picture))throw std::runtime_error("actual firmware consumer rejected picture: "+doubleshot::firmware_fixture::lastError);
        ++simulatedPictures_;std::lock_guard guard(simulatedCreditLock_);AdvanceSimulatedDisplay();simulatedCredit_.Accepted(sequence);
        if(testDeviceClock_)simulatedDisplay_.Arrive(sequence);else simulatedCredit_.Complete(sequence,d::Now());
    }
    void AdvanceSimulatedDisplay(){
        if(!testDeviceClock_)return;
        simulatedDisplay_.Advance(d::Now(),[&](auto seq,auto at){simulatedCredit_.Complete(seq,at+1000);},[&](auto seq,auto at){if(testDisplay_.is_open())testDisplay_<<seq<<','<<at<<'\n';});
    }
    void RequireIdr(){idr_=true;epoch_.fetch_add(1,std::memory_order_acq_rel);}
    void AdvanceCredit(std::int64_t sequence){auto current=completed_.load();while(current<sequence&&!completed_.compare_exchange_weak(current,sequence)){};}
    unsigned Control(acc::Op op,const std::uint8_t* data,unsigned size){
        std::array<std::uint8_t,acc::MaxControl> body{};if(!++rpcId_)++rpcId_;
        const auto n=acc::Control(body.data(),op,rpcId_,data,size);
        if(!n)throw std::runtime_error("Accessory request rejected by read-only policy");
        Send(acc::ControlRecord,rpcId_,std::span(body).first(n));return rpcId_;
    }
    unsigned IrControl(const std::uint8_t* data,unsigned size){
        if(!ir::Request(data,size))throw std::runtime_error("IR probe rejected an application/raw/write command");
        std::array<std::uint8_t,24> body{};if(!++rpcId_)++rpcId_;
        body[0]=1;body[1]=3;acc::Put32(body.data()+4,rpcId_);std::copy_n(data,size,body.begin()+8);
        if(!ir::Control(body.data(),size+8))throw std::runtime_error("Invalid IR probe envelope");
        Send(acc::ControlRecord,rpcId_,std::span(body).first(size+8));return rpcId_;
    }
    unsigned ExtendedControl(acc::Op op,const std::uint8_t* data,unsigned size){
        std::array<std::uint8_t,acc::MaxExtendedControl> body{};if(!++rpcId_)++rpcId_;
        const auto n=acc::ExtendedControl(body.data(),op,rpcId_,data,size);
        if(!n)throw std::runtime_error("Invalid bounded accessory extension");
        Send(acc::ExtendedControlRecord,rpcId_,std::span(body).first(n));return rpcId_;
    }
    bool NfcActive()const{return scan_.Active()||rawScan_.Active()||rawWrite_.Active();}
    void CancelNfc(){scan_.Cancel();rawScan_.Cancel();rawWrite_.Cancel();}
    void NfcReply(unsigned error,const std::uint8_t* p,unsigned n,std::uint64_t now){if(rawWrite_.Active())rawWrite_.Reply(error,p,n,now);else if(rawNfc_)rawScan_.Reply(error,p,n,now);else scan_.Reply(error,p,n,now);}
    void FinishNativeIr(unsigned error,const std::uint8_t* p=nullptr,unsigned n=0){
        if(n>nativeIrReply_.size()){error=acc::Unsupported;n=0;}
        nativeIrError_=error;nativeIrBytes_=n;if(n)std::copy_n(p,n,nativeIrReply_.begin());nativeIrDone_=true;nativeRpc_=0;
    }
    void NativeIrTick(std::uint64_t now,unsigned request,unsigned lease,unsigned bytes,const std::uint8_t* command){
        if(request!=lastNativeIr_){
            lastNativeIr_=request;nativeIrDone_=false;
            if(!(accessoryCaps_&doubleshot::ir_transport::Capability))FinishNativeIr(acc::NotReady);
            else if(NfcActive()||pendingRpc_||irProbe_.Active()||probeRpc_||nativeRpc_)FinishNativeIr(acc::Busy);
            else if(!doubleshot::ir_transport::Request(command,bytes))FinishNativeIr(acc::Unsupported);
            else{nativeCommand_=command[0];nativeRpc_=ExtendedControl(acc::Op::Ir,command,bytes);nativeIrDeadline_=now+acc::RpcTimeoutUs(acc::Op::Ir,command,bytes)+500'000;}
        }
        if(nativeRpc_&&now>=nativeIrDeadline_)FinishNativeIr(acc::Timeout);
        if(nativeIrDone_&&ipc_.With([&](d::Shared& s){if(s.irRequest==lastNativeIr_){s.irResult=lastNativeIr_;s.irError=nativeIrError_;s.irReplyBytes=nativeIrBytes_;std::copy_n(nativeIrReply_.begin(),nativeIrBytes_,s.irReply.begin());}},1))nativeIrDone_=false;
        const bool hold=lease||nativeRpc_;
        if((accessoryCaps_&doubleshot::ir_transport::Capability)&&(hold!=nativeLease_||(hold&&now>=nativeLeaseDue_))){
            const std::uint8_t value=hold;ExtendedControl(acc::Op::IrLease,&value,1);nativeLease_=hold;nativeLeaseDue_=now+1'000'000;
        }
    }
    void AccessoryTick(){
        std::lock_guard guard(accessoryLock_);const auto now=d::Now();unsigned mask=0,request=0,cancel=0;
        unsigned irWord=0,nativeRequest=0,nativeLease=0,nativeBytes=0;std::array<std::uint8_t,520> nativeCommand{};
        if(!ipc_.With([&](d::Shared& s){mask=s.captureMask;request=s.nfcRequest;cancel=s.nfcCancelRequest;irWord=s.reserved;
            nativeRequest=s.irRequest;nativeLease=s.irLease;if(nativeRequest!=lastNativeIr_){nativeBytes=s.irBytes;if(nativeBytes<=nativeCommand.size())std::copy_n(s.irCommand.begin(),nativeBytes,nativeCommand.begin());}
        },1))return;
        unsigned writeRequest{},writeCancel{};doubleshot::physical_nfc::Tag writeBefore{},writeAfter{};
        if(!ipc_.With([&](d::Shared& s){writeRequest=s.nfcWriteRequest;writeCancel=s.nfcWriteCancel;
            if(writeRequest!=lastWrite_){writeBefore=s.nfcWriteBefore;writeAfter=s.nfcWriteAfter;}
        },1))return;
        if(!ready_||!accessoryCaps_){
            CancelNfc();pendingRpc_=0;lastCapture_=~0u;lastNfc_=request;lastNfcCancel_=cancel;haveTag_=nfcSaved_=false;
            mic_.Reset();assembly_.Reset();camera_.Reset();stockCamera_.Reset();
            irProbe_.Cancel();probeRpc_=0;
            nativeRpc_=0;nativeIrDone_=false;lastNativeIr_=nativeRequest;nativeLease_=false;nativeLeaseDue_=0;
            lastWrite_=writeRequest;lastWriteCancel_=writeCancel;writeDone_=false;
            ipc_.With([&](d::Shared& s){s.micRead=s.micWrite;s.cameraBytes=0;
                // Country belongs to the C5, not to GamePad readiness. An off
                // GamePad must not discard the board's persistent confirmation.
                if(!hello_){s.countryStamp=0;s.countryConfigured=0;}
                s.nfcCancelled=cancel;
                if(request!=s.nfcResult){s.nfcResult=request;s.nfcError=acc::NotReady;}
                if(s.reserved&ir::RequestBit)s.reserved=(s.reserved&0x7fff0000)|acc::NotReady;
                s.irLease=0;if(s.irRequest!=s.irResult){s.irResult=s.irRequest;s.irError=acc::NotReady;s.irReplyBytes=0;}
                if(s.nfcWriteRequest!=s.nfcWriteResult){s.nfcWriteResult=s.nfcWriteRequest;s.nfcWriteError=acc::NotReady;s.nfcWritePages=0;}
            },1);return;
        }
        if(cancel!=lastNfcCancel_){
            lastNfcCancel_=cancel;lastNfc_=request;haveTag_=false;nfcSaved_=true;
            if(!rawWrite_.Active()&&!(rawNfc_?rawScan_.Stop(now):scan_.Stop(now)))pendingRpc_=0;
            ipc_.With([&](d::Shared& s){s.nfcResult=request;s.nfcError=acc::NotReady;},10);
        }
        if(!NfcActive())ipc_.With([&](d::Shared& s){s.nfcCancelled=lastNfcCancel_;},1);
        NativeIrTick(now,nativeRequest,nativeLease,nativeBytes,nativeCommand.data());
        if(writeCancel!=lastWriteCancel_){lastWriteCancel_=writeCancel;if(rawWrite_.Active()&&!rawWrite_.Stop(now))pendingRpc_=0;}
        if(writeRequest!=lastWrite_){
            lastWrite_=writeRequest;writeDone_=false;writePages_=0;
            if(!(accessoryCaps_&acc::CapNfcRawWrite)){writeError_=acc::NotReady;writeDone_=true;}
            else if(NfcActive()||pendingRpc_||irProbe_.Active()||probeRpc_||nativeRpc_||nativeLease_){writeError_=acc::Busy;writeDone_=true;}
            else if(!rawWrite_.Begin(writeBefore,writeAfter,now)){writeError_=acc::Unsupported;writeDone_=true;}
        }
        if((irWord&ir::RequestBit)&&!irProbe_.Active()&&!probeRpc_&&((irWord>>16)&0x7fff)!=lastIr_){
            lastIr_=(irWord>>16)&0x7fff;
            if(!(accessoryCaps_&ir::Capability)||NfcActive()||pendingRpc_||nativeRpc_)ipc_.With([&](d::Shared& s){s.reserved=(lastIr_<<16)|acc::Busy;},1);
            else irProbe_.Begin(now);
        }
        if(probeRpc_&&now>=probeDeadline_){irProbe_.Reply(acc::Timeout,nullptr,0,now);probeRpc_=0;}
        irProbe_.Poll(now,[&](const std::uint8_t* p,unsigned n){probeRpc_=IrControl(p,n);probeDeadline_=now+1500000;return true;});
        unsigned irResult=0;if(irProbe_.Take(irResult))ipc_.With([&](d::Shared& s){s.reserved=(lastIr_<<16)|(irResult&0xffff);},10);
        mask&=((accessoryCaps_&acc::CapMic)?1:0)|((accessoryCaps_&acc::CapCameraEncoded)?2:0);
        if(mask!=lastCapture_||now>=nextCapture_){const std::uint8_t value=std::uint8_t(mask);captureLog_=mask!=lastCapture_;
            captureRpc_=Control(acc::Op::Capture,&value,1);lastCapture_=mask;nextCapture_=now+1'000'000;
            if(captureLog_)std::cout<<"physical capture requested: mask="<<mask<<" firmware_capabilities="<<accessoryCaps_<<'\n'<<std::flush;
            if(!(mask&1)){mic_.Reset();ipc_.With([](d::Shared& s){s.micRead=s.micWrite;},1);}
            if(!(mask&2)){camera_.Reset();stockCamera_.Reset();ipc_.With([](d::Shared& s){s.cameraBytes=0;s.cameraStamp=0;},1);}
        }
        if(request!=lastNfc_&&!NfcActive()&&!irProbe_.Active()&&!probeRpc_&&!nativeRpc_){
            lastNfc_=request;nfcSaved_=haveTag_=false;rawNfc_=(accessoryCaps_&acc::CapNfcRawRead)!=0;
            if(rawNfc_)rawScan_.Begin(now);else scan_.Begin(now);
        }
        if(pendingRpc_&&now>=rpcDeadline_){NfcReply(acc::Timeout,nullptr,0,now);pendingRpc_=0;}
        if(!irProbe_.Active()&&!probeRpc_&&!nativeRpc_){
            if(rawWrite_.Active())rawWrite_.Poll(now,[&](bool extended,const std::uint8_t* p,unsigned n){pendingRpc_=extended?ExtendedControl(acc::Op::Nfc,p,n):Control(acc::Op::Nfc,p,n);rpcDeadline_=now+acc::RpcTimeoutUs(acc::Op::Nfc,p,n)+500'000;return true;});
            else if(rawNfc_)rawScan_.Poll(now,[&](bool extended,const std::uint8_t* p,unsigned n){pendingRpc_=extended?ExtendedControl(acc::Op::Nfc,p,n):Control(acc::Op::Nfc,p,n);rpcDeadline_=now+acc::RpcTimeoutUs(acc::Op::Nfc,p,n)+500'000;return true;});
            else scan_.Poll(now,[&](const std::uint8_t* p,unsigned n){pendingRpc_=Control(acc::Op::Nfc,p,n);rpcDeadline_=now+1'500'000;return true;});
        }
        if(rawWrite_.Take(writeError_,writePages_)){
            writeDone_=true;std::cout<<"physical NFC write: verified="<<!writeError_<<" error="<<writeError_<<" acknowledged_pages="<<writePages_<<'\n'<<std::flush;
        }
        if(writeDone_&&ipc_.With([&](d::Shared& s){if(s.nfcWriteRequest==lastWrite_){s.nfcWriteResult=lastWrite_;s.nfcWriteError=writeError_;s.nfcWritePages=writePages_;}},1))writeDone_=false;
        std::array<std::uint8_t,532> readable{};
        if(rawNfc_&&rawScan_.Take(readable)){std::fill(nfcTag_.begin(),nfcTag_.end(),0);std::copy(readable.begin(),readable.end(),nfcTag_.begin());nfcBytes_=532;haveTag_=true;}
        else if(!rawNfc_&&scan_.Take(nfcTag_)){nfcBytes_=540;haveTag_=true;}
        if(haveTag_&&!nfcSaved_){nfcSaved_=ipc_.With([&](d::Shared& s){s.physicalTag=nfcTag_;s.nfcBytes=nfcBytes_;s.nfcResult=lastNfc_;s.nfcError=0;},10);
            if(nfcSaved_)std::cout<<"physical NFC: validated read-only snapshot bytes="<<nfcBytes_<<'\n';}
        const auto nfcError=rawNfc_?rawScan_.Error():scan_.Error();
        if(lastNfc_&&!NfcActive()&&!haveTag_)ipc_.With([&](d::Shared& s){s.nfcResult=lastNfc_;s.nfcError=nfcError?nfcError:acc::NotReady;s.nfcBytes=0;},1);
    }
    void AccessoryFeedback(const d::Record& r){
        std::lock_guard guard(accessoryLock_);acc::Message message;const auto now=d::Now();
        if(!assembly_.Feed(r.payload.data(),unsigned(r.payload.size()),now,message))return;
        const auto kind=acc::Kind(r.payload[1]);
        if(kind==acc::Kind::Rpc){
            if(message.id==captureRpc_&&message.size>=4&&message.data[0]==std::uint8_t(acc::Op::Capture)){
                const auto error=acc::Le16(message.data.data()+2);
                if(captureLog_||error)std::cout<<"physical capture acknowledgement: mask="<<lastCapture_<<" error="<<error<<'\n'<<std::flush;
                captureLog_=false;
            }
            if(message.id==probeRpc_&&message.size>=4&&message.data[0]==std::uint8_t(acc::Op::Ir)){
                irProbe_.Reply(acc::Le16(message.data.data()+2),message.data.data()+4,message.size-4,now);probeRpc_=0;
            }
            if(message.id==pendingRpc_&&message.size>=4&&message.data[0]==std::uint8_t(acc::Op::Nfc)){
                NfcReply(acc::Le16(message.data.data()+2),message.data.data()+4,message.size-4,now);pendingRpc_=0;
            }
            if(message.id==nativeRpc_&&message.size>=4&&message.data[0]==std::uint8_t(acc::Op::Ir)){
                auto error=acc::Le16(message.data.data()+2);const auto* body=message.data.data()+4;const auto n=message.size-4;
                if(!error&&!doubleshot::ir_transport::Reply(nativeCommand_,body,n))error=acc::Unsupported;
                FinishNativeIr(error,error?nullptr:body,error?0:n);
            }
        }else if(kind==acc::Kind::Mic&&(lastCapture_&1)){
            mic_.Feed(message.data.data(),message.size,now,[&](const auto& pcm){ipc_.With([&](d::Shared& s){
                if(s.micWrite-s.micRead>=6){++s.micRead;++s.micDrops;}
                auto& slot=s.microphone[s.micWrite++%6];slot.bytes=640;slot.stamp=now;std::copy(pcm.begin(),pcm.end(),slot.data.begin());
            },1);});
        }else if(kind==acc::Kind::Camera&&(lastCapture_&2)){
            acc::VideoHeader header;
            const bool valid=acc::CameraPacket(message.data.data(),message.size,header);++cameraPackets_;
            if(valid)stockCamera_.Packet(header.seq);else stockCamera_.Reset();
            if(cameraPackets_<=3||cameraPackets_%120==0)std::cout<<"physical camera packets="<<cameraPackets_<<" header_valid="<<valid<<" packet_bytes="<<message.size<<'\n'<<std::flush;
            if(valid&&header.begin)std::copy_n(message.data.begin()+8,8,cameraOptions_.begin());
            camera_.Feed(message.data.data(),message.size,now,[&](const auto* data,unsigned n,const auto* ends,unsigned chunks,std::uint32_t){
                if(++cameraFrames_<=3||cameraFrames_%30==0)std::cout<<"physical camera assembled_frames="<<cameraFrames_<<" frame_bytes="<<n<<" chunks="<<chunks<<'\n'<<std::flush;
                DumpCamera(data,n,ends,chunks);
                std::vector<std::uint8_t> framed;
                if(doubleshot::camera::ReadStockOptions(cameraOptions_).valid){
                    framed=stockCamera_.Frame(std::span(data,n),std::span(ends,chunks),cameraOptions_,now);
                    if(framed.empty())return;
                    data=framed.data();n=unsigned(framed.size());chunks=1;ends=&n;
                }
                ipc_.With([&](d::Shared& s){s.cameraBytes=n;s.cameraChunks=chunks;s.cameraStamp=now;++s.cameraSequence;
                    std::copy_n(data,n,s.cameraCoded.begin());std::copy_n(ends,chunks,s.cameraEnds.begin());
                },1);
            });
        }
    }
    void DumpCamera(const std::uint8_t* bytes,unsigned size,const unsigned* ends,unsigned chunks)noexcept{
        if(!diagnosticCamera_||diagnosticFrames_>=3)return;
        try{
            std::filesystem::create_directories(diagnosticPath_);
            const auto base=L"camera-"+std::to_wstring(diagnosticFrames_++);
            std::ofstream payload(diagnosticPath_/(base+L".vcl"),std::ios::binary);
            payload.write(reinterpret_cast<const char*>(bytes),size);
            std::ofstream metadata(diagnosticPath_/(base+L".txt"));
            metadata<<"format=stock-vstrm-vcl\nbytes="<<size<<"\nchunks="<<chunks<<"\nchunk_ends=";
            for(unsigned i=0;i<chunks;++i)metadata<<ends[i]<<',';
            metadata<<"\nfirst_extended_header_hex="<<std::hex;
            for(auto value:cameraOptions_)metadata<<unsigned(value/16)<<unsigned(value%16);
            metadata<<"\nphysical_profile_verified=false\n";
            payload.close();metadata.close();
            if(!payload||!metadata)throw std::runtime_error("write failed");
            std::cout<<"Opt-in camera diagnostic saved one bounded sample locally; it may contain a face. No credentials or NFC data were captured.\n";
        }catch(...){diagnosticCamera_=false;std::cout<<"Camera diagnostic could not be written; live transport continues without a dump.\n";}
    }
    void Feedback(const d::Record& r) {
        lastRx_=d::Now();
        if(r.type==BRIDGE_HELLO&&r.payload.size()==8){
            const unsigned version=r.payload[0]|(r.payload[1]<<8);
            if(version!=3&&version!=4&&version!=5&&version!=6)throw std::runtime_error("unsupported bridge firmware protocol");
            fragmented_=version>=5;
            countryCap_=(acc::Le16(r.payload.data()+2)&DS_COUNTRY_CAPABILITY)!=0;
            firmwareVersion_=version;
            accessoryCaps_=version>=4?acc::Le16(r.payload.data()+2)&(31u|acc::CapNfcRawRead|acc::CapNfcRawWrite|doubleshot::ir_transport::Capability):0;
            const auto boot=d::Read32(r.payload.data()+4);
            if(!bootKnown_||boot!=boot_)std::cerr<<"firmware hello version="<<version<<" capabilities="<<accessoryCaps_.load()<<" raw_capabilities="<<acc::Le16(r.payload.data()+2)<<" boot="<<boot<<'\n'<<std::flush;
            ipc_.With([](d::Shared& s){s.capabilities|=d::AdapterIdentified;},2);
            if(bootKnown_&&boot!=boot_){
                ready_=started_=false;awaitingReady_=false;RequireIdr();
                std::lock_guard guard(accessoryLock_);CancelNfc();pendingRpc_=0;lastCapture_=~0u;
                haveTag_=nfcSaved_=false;mic_.Reset();assembly_.Reset();camera_.Reset();stockCamera_.Reset();
                irProbe_.Cancel();probeRpc_=0;
                nativeRpc_=0;nativeIrDone_=false;nativeLease_=false;nativeLeaseDue_=0;
                ipc_.With([&](d::Shared& s){lastNfc_=s.nfcRequest;
                    if(s.nfcRequest!=s.nfcResult){s.nfcResult=s.nfcRequest;s.nfcError=acc::NotReady;}
                    s.micRead=s.micWrite;s.cameraBytes=0;s.countryStamp=0;s.countryConfigured=0;
                    if(s.reserved&ir::RequestBit)s.reserved=(s.reserved&0x7fff0000)|acc::NotReady;
                    lastNativeIr_=s.irRequest;s.irLease=0;s.irResult=s.irRequest;s.irError=acc::NotReady;s.irReplyBytes=0;
                },10);
            }
            boot_=boot;bootKnown_=true;hello_=true;
        }else if(r.type==BRIDGE_STATE&&hello_&&r.payload.size()==4){
            const bool connected=r.payload[0]!=0;
            if(connected!=ready_)std::cerr<<"firmware connected="<<connected<<'\n'<<std::flush;
            if(!connected){started_=false;awaitingReady_=false;if(ready_)RequireIdr();}
            ready_=connected;
            ipc_.With([&](d::Shared& s){s.pairingCode=r.payload[1]?r.payload[2]:0xffffffffu;
                s.capabilities=d::Video|d::Speakers|d::Input|d::Touch|d::Motion|d::Rumble|d::AdapterIdentified;
                if(countryCap_)s.capabilities|=d::CountryConfig;
                if(accessoryCaps_&acc::CapMic)s.capabilities|=d::Microphone;
                if(accessoryCaps_&acc::CapCameraEncoded)s.capabilities|=d::CameraEncoded;
                if(accessoryCaps_&(acc::CapNfcRead|acc::CapNfcRawRead))s.capabilities|=d::PhysicalNfc;
                if(accessoryCaps_&doubleshot::ir_transport::Capability)s.capabilities|=d::NativeIr;
                if(accessoryCaps_&acc::CapNfcRawWrite)s.capabilities|=d::PhysicalNfcWrite;
                if(accessoryCaps_&ir::Capability)s.capabilities|=d::IrReadOnlyProbe;
                if(!connected){s.inputStamp=0;d::Status(s,r.payload[1]?d::State::Pairing:d::State::Waiting,
                    r.payload[1]?"Pairing mode: use the displayed code and red SYNC button":"USB adapter ready; turn on the paired GamePad to connect automatically");}
                else if(!started_)d::Status(s,d::State::Ready,"GamePad paired; preparing video stream");
            },2);
        }else if(r.type==DS_COUNTRY_RESPONSE&&hello_&&countryCap_&&r.payload.size()==8&&r.payload[0]==1&&r.payload[1]<=3&&r.payload[4]<=1){
            const unsigned cc=ds_country_pack((const char*)r.payload.data()+2),status=r.payload[1];
            if(ds_country_index(cc)<0)return;
            ipc_.With([&](d::Shared& s){s.countryCode=cc;s.countryConfigured=r.payload[4];s.countryRestarting=status==1;s.countryStamp=d::Now();
                if(s.countryRequest!=s.countryResult){
                    if(status==0&&s.countryConfigured&&cc==s.newCountryCode){s.countryResult=s.countryRequest;s.countryError=0;}
                    else if(status>=2&&r.sequence==s.countryRequest){s.countryResult=s.countryRequest;s.countryError=status;}
                }
            },10);
        }else if(r.type==acc::FragmentRecord&&hello_&&ready_&&accessoryCaps_){AccessoryFeedback(r);
        }else if(r.type==BRIDGE_INPUT&&hello_&&ready_&&r.payload.size()==128){
            ipc_.With([&](d::Shared& s){std::copy(r.payload.begin(),r.payload.end(),s.input.begin());s.inputStamp=d::Now();s.inputSequence=r.sequence;},2);
            std::lock_guard guard(accessoryLock_);rawScan_.Input(r.payload[80]&15,d::Now());rawWrite_.Input(r.payload[80]&15,d::Now());
        }else if(r.type==BRIDGE_STREAM_READY&&r.sequence==VIDEO_STREAM_PROFILE&&hello_&&ready_&&awaitingReady_.exchange(false))started_=true;
        else if(r.type==BRIDGE_FRAME_DONE&&hello_&&ready_&&started_&&r.sequence<sequence_)AdvanceCredit(r.sequence);
        else if(r.type==BRIDGE_IDR_REQUEST){
            RequireIdr();++idrRequests_;
            // A request does not free older C5 allocations. Completed/rejected
            // whole records still return credits; a locally cancelled partial
            // picture is removed by the sender without retiring older records.
        }
        else if(r.type==BRIDGE_ERROR){
            const std::string message(r.payload.begin(),r.payload.end());
            if(!ready_&&message=="Not enough bridge memory for this picture"){
                std::cerr<<"discarded late picture after GamePad disconnect\n"<<std::flush;return;
            }
            std::cerr<<"firmware error next_sequence="<<sequence_<<" completed="<<completed_<<" stream="<<streamSerial_<<" idr_requests="<<idrRequests_<<'\n'<<std::flush;
            throw std::runtime_error(message);
        }
    }
    bool Send(unsigned type,unsigned sequence,std::span<const std::uint8_t> payload) {
        // Test-only service jitter before USB ingress; audio remains independent.
        if(simulate_&&testDeviceClock_&&type==VIDEO_FRAME)Sleep(3+sequence%5);
        if(type==VIDEO_FRAME&&fragmented_){
            const auto sendingEpoch=epoch_.load();
            std::array<std::uint8_t,VF_MAX_BYTES> part{};const auto crc=d::Crc(payload);
            for(unsigned offset=0;offset<payload.size();){
                // Physical measurements favor 60-byte writes at depth eight.
                // Fence each 768-byte fragment, allowing due audio/control its
                // next turn without a deep video backlog in Windows.
                constexpr unsigned piece=VF_DATA_BYTES;
                const auto count=std::min<unsigned>(piece,unsigned(payload.size())-offset);
                vf_put32(part.data(),unsigned(payload.size()));vf_put32(part.data()+4,offset);vf_put32(part.data()+8,crc);
                std::copy_n(payload.begin()+offset,count,part.begin()+VF_HEADER_BYTES);
                while(!stop_){
                    const auto due=nextAudioDue_.load(),now=d::Now();
                    // Give already-due audio its turn before another video
                    // record; future audio can interrupt at the next boundary.
                    if(!due||now<due||now>due+40'000)break;
                    ++audioDefers_;Sleep(1);
                }
                if(!writer_.With(false,[&]{
                    // Once assigned a wire ID, finish this picture even if an
                    // IDR request arrives. Cancelling halfway consumes an ID
                    // that the firmware never sees as a whole record.
                    if(!ready_||!started_)return false;
                    if(simulate_&&testOldCancellation_&&sendingEpoch!=epoch_)return false; // negative regression control only
                    return WriteRecord(VF_RECORD_TYPE,sequence,std::span(part).first(VF_HEADER_BYTES+count));
                }))return false;
                offset+=count;
            }
            return true;
        }
        const auto started=d::Now();
        const auto write=[&]{
            if(type==VIDEO_FRAME&&(!ready_||!started_))return false;
            return WriteRecord(type,sequence,payload);
        };
        const bool result=writer_.With(type!=VIDEO_FRAME,write);
        if(type==AUDIO_DATA_ADPCM){
            const auto now=d::Now();audioSendMax_=std::max(audioSendMax_.load(),now-started);
            const auto before=lastAudioSent_.exchange(now);if(before&&now-before<2'000'000)audioGapMax_=std::max(audioGapMax_.load(),now-before);
        }
        return result;
    }
    bool WriteRecord(unsigned type,unsigned sequence,std::span<const std::uint8_t> payload){
        Bytes record(RECORD_HEADER_SIZE+payload.size());record_encode(record.data(),"TVU1",std::uint8_t(type),sequence,payload.data(),payload.size());
        if(simulate_){
            if(simulatedControlTap_)simulatedControlTap_(type,payload);
            if(type==STREAM_BEGIN){vf_cancel(&simulatedAssembly_);if(!doubleshot::firmware_fixture::Begin(payload,sequence))throw std::runtime_error("actual firmware rejected stream begin");}
            if(testUsbRate_)Sleep(DWORD((record.size()*1000+testUsbRate_-1)/testUsbRate_));
            if(type==VF_RECORD_TYPE&&vf_feed(&simulatedAssembly_,sequence,payload.data(),payload.size())<0)throw std::runtime_error("Invalid simulated video fragment");
            if(type==VF_RECORD_TYPE&&testIdrRequest_&&!testIdrInjected_&&sequence>=2&&d::Read32(payload.data())>d::Read32(payload.data()+4)+payload.size()-VF_HEADER_BYTES){testIdrInjected_=true;Feedback(d::Record{BRIDGE_IDR_REQUEST,0,{}});std::osyncstream(std::cout)<<"test IDR requested during picture send\n";}
            if(type==VIDEO_FRAME)AcceptSimulatedPicture(sequence,payload);
            if(type==AUDIO_DATA_ADPCM){
                std::array<std::uint8_t,AUDIO_CHUNK_BYTES> pcm{};
                if(payload.size()!=ADPCM_BLOCK_BYTES||!adpcm_decode_block(payload.data(),pcm.data()))throw std::runtime_error("invalid simulated ADPCM record");
            }
            return true;
        }
        // Finish an in-progress record on normal stop. Cancelling it halfway
        // would leave END/capture-off inside a truncated payload. Each record
        // still has the writer's bounded timeout and disconnect cancellation.
        const auto error=usbWriter_.Write(serial_.value,record,60,8,nullptr);
        if(error){if(stop_)return false;SetLastError(error);throw std::runtime_error("USB asynchronous write failed");}
        return true;
    }
    d::Ipc& ipc_;const bool simulate_;bool fixtureCamera_{},diagnosticCamera_{};unsigned diagnosticFrames_{};
    d::BoundedWriter usbWriter_;d::AsyncReader usbReader_;std::atomic_uint epoch_{1};std::mutex streamLock_;
    std::atomic_bool awaitingReady_{};std::atomic_uint streamSerial_{},idrRequests_{},sourceStampRegressions_{};
    std::atomic_uint64_t nextAudioDue_{};std::atomic_uint audioDefers_{};
    FrameAckRetry simulatedCredit_;ClockedDisplay simulatedDisplay_;std::mutex simulatedCreditLock_;std::atomic_uint simulatedAckRetries_{};bool testRetryAcks_{},testIdrRequest_{},testIdrInjected_{},testDeviceClock_{},testSingleCredit_{},testOldCancellation_{};
    std::filesystem::path diagnosticPath_;std::array<std::uint8_t,8> cameraOptions_{};Handle serial_;Encoder encoder_;d::RecordWriter writer_;
    std::atomic_bool hello_{},ready_{},started_{},idr_{true},stop_{},failed_{},feedbackTimedOut_{};
    std::atomic_bool countryCap_{};unsigned countrySent_{},countryTries_{};std::uint64_t countrySentAt_{};
    std::atomic_bool fragmented_{};std::atomic_uint firmwareVersion_{};unsigned testUsbRate_{};bool testLegacyBudget_{},testDropAck_{},testAckInjected_{};std::uint64_t testAckUntil_{},previousSent_{};
    std::ofstream testRecords_,testSamples_,testTimes_,testDisplay_,hardwareTimes_;
    video_fragments_t simulatedAssembly_{};Bytes simulatedPicture_;unsigned simulatedPictures_{};
    std::atomic_uint64_t audioSendMax_{},audioGapMax_{},lastAudioSent_{};
    std::atomic_uint sequence_{},frames_{},audioCount_{},audioNonzero_{},playoutDrops_{},playoutUnderruns_{},idleAudioBlocks_{},primingAudioBlocks_{},lateAudioWaits_{};
    std::atomic_int64_t completed_{-1};std::uint32_t boot_{};bool bootKnown_{};std::atomic_uint64_t lastRx_{};
    std::atomic_uint accessoryCaps_{};std::mutex accessoryLock_;acc::Assembly assembly_;acc::CameraAssembly camera_;doubleshot::camera::StockFramer stockCamera_;acc::MicPcm mic_;acc::NfcScan scan_;
    unsigned rpcId_{},pendingRpc_{},lastNfc_{},lastNfcCancel_{},lastCapture_{~0u},captureRpc_{},cameraPackets_{},cameraFrames_{};std::uint64_t rpcDeadline_{},nextCapture_{};bool nfcSaved_{},haveTag_{},captureLog_{};
    ir::Probe irProbe_;unsigned probeRpc_{},lastIr_{};std::uint64_t probeDeadline_{};
    std::array<std::uint8_t,540> nfcTag_{};
    acc::RawNfcScan rawScan_;bool rawNfc_{};unsigned nfcBytes_{};
    acc::RawNfcWrite rawWrite_;unsigned lastWrite_{},lastWriteCancel_{},writeError_{},writePages_{};bool writeDone_{};
    std::function<void(unsigned,std::span<const std::uint8_t>)> simulatedControlTap_;
    unsigned lastNativeIr_{},nativeRpc_{},nativeCommand_{},nativeIrError_{},nativeIrBytes_{};std::uint64_t nativeIrDeadline_{},nativeLeaseDue_{};
    bool nativeIrDone_{},nativeLease_{};std::array<std::uint8_t,520> nativeIrReply_{};
};
int wmain(int argc,wchar_t** argv) {
    try {
        d::TimingScope timer;
        if(argc==2&&std::wstring_view(argv[1])==L"--timing-check"){
            const auto start=d::Now();for(unsigned i=0;i<30;++i)Sleep(2);
            const auto elapsed=d::Now()-start;std::cout<<"timing_policy="<<timer.PolicyApplied()<<" sleep_2ms_average_us="<<elapsed/30<<'\n';
            return elapsed<200000?0:1;
        }
        if(argc==3&&(std::wstring_view(argv[1])==L"--accessory-self-test"||std::wstring_view(argv[1])==L"--country-self-test"||std::wstring_view(argv[1])==L"--native-accessory-self-test"||std::wstring_view(argv[1])==L"--physical-write-self-test")){
            d::Ipc ipc;const auto name=L"Local\\DoubleShotDevice-accessory-"+std::to_wstring(GetCurrentProcessId());
            if(!ipc.Open(name,true))throw std::runtime_error("accessory test IPC unavailable");
            Bridge bridge(ipc,L"SIMULATE",argv[2],true);
            if(std::wstring_view(argv[1])==L"--country-self-test")bridge.CountrySelfTest();else if(std::wstring_view(argv[1])==L"--native-accessory-self-test")bridge.NativeAccessorySelfTest();else if(std::wstring_view(argv[1])==L"--physical-write-self-test")bridge.PhysicalWriteSelfTest();else bridge.AccessorySelfTest();return 0;
        }
        if(argc<5){std::cerr<<"Usage: GamePadBridge.exe <shared mapping> <COMn|SIMULATE> <encoder.exe> <seconds or 0>\n";return 2;}
        d::Ipc ipc;if(!ipc.Open(argv[1],false))throw std::runtime_error("private device mapping unavailable");
        const bool simulated=std::wstring_view(argv[2])==L"SIMULATE";
        // Simulation mappings also use fixture names. Real receiver mappings
        // already contain the owner PID, without changing the shared ABI.
        std::unique_ptr<d::ReceiverOwner> owner;
        if(!simulated)owner=std::make_unique<d::ReceiverOwner>(argv[1]);
        Bridge bridge(ipc,argv[2],argv[3],simulated);
        const auto result=bridge.Run(unsigned(std::stoul(argv[4])),owner.get());
        if(!simulated&&result==d::C5FeedbackTimeoutExit&&argc==6&&std::wstring_view(argv[5])==L"--allow-c5-reset")return bridge.RecoverC5(owner.get());
        if(result==d::C5FeedbackTimeoutExit)std::cerr<<"c5_recovery reset_deferred=1 reason=no_receiver_permission_or_cooldown\n"<<std::flush;
        return result;
    }catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
}
