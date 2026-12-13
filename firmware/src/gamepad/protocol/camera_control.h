// SPDX-License-Identifier: MIT
// Fixed camera-only commands, independently serialized from documented captures.
// Reference: ben4shot/drc f1d663f3 docs/gamepad/camara.md. No raw RPC interface.
#pragma once
#include <cstdint>
#include <cstring>
namespace doubleshot::camera_control {
class Startup {
public:
    void Update(bool wanted,bool ready,std::uint64_t now){
        if(!wanted||!ready){active_=configured_=pulse_=sentCamera_=false;sequence_=tries_=0;next_=0;return;}
        if(!active_){active_=pulse_=true;configured_=false;next_=now;tries_=sequence_=0;}
    }
    template<class Send> void Poll(std::uint64_t now,unsigned& sequence,Send&& send){
        if(!active_||configured_||now<next_)return;
        if(tries_>=4){tries_=0;sequence_=0;next_=now+3'000'000;return;}
        if(!tries_)sequence_=(sequence++&0xffffu);
        // Keep640x480, but request the documented lower camera bitrate.
        // The0x0fbc profile overran USB uplink queues in the physical test.
        std::uint8_t query[24]{};query[4]=16;query[6]=std::uint8_t(sequence_);query[7]=std::uint8_t(sequence_>>8);
        query[8]=0x7e;query[9]=1;query[13]=0x40;query[14]=4;query[15]=8;
        query[19]=4;query[21]=2;query[22]=0x03;query[23]=0xe8;
        send(query,sizeof(query));++tries_;next_=now+300'000;
    }
    bool Reply(const std::uint8_t* p,unsigned n){
        if(!active_||configured_||!tries_||n!=20||p[0]!=2||p[1]||p[2]||p[3]||p[4]!=12||p[5]||
            p[6]!=(sequence_&255)||p[7]!=(sequence_>>8)||p[8]!=0x7e||p[9]!=1||
            p[10]||p[11]||p[12]||p[13]!=9||p[14]!=4||p[15]!=8||p[18]||p[19])return false;
        if(!p[16]&&!p[17])configured_=true;
        return true;
    }
    void Prepare(std::uint8_t* p,unsigned sequence=0){
        p[14]=p[15]=p[16]=p[17]=0;sentCamera_=active_&&configured_;
        if(!sentCamera_)return;uvcSequence_=sequence&0xffff;
        std::memset(p+18,0,30);
        p[16]=1;p[17]=pulse_?1:0;p[19]=2;p[28]=0x70;
        p[32]=p[33]=0x40;p[34]=3;p[36]=0x2d;p[39]=1;
        if(!pulse_){std::memcpy(p+20,registers_,4);std::memcpy(p+40,registers_+4,4);}
    }
    void UvcReply(const std::uint8_t* p,unsigned sequence=0){
        if(!sentCamera_||!active_||!configured_||(sequence&0xffff)!=uvcSequence_)return;
        std::memcpy(registers_,p+4,8);pulse_=false;
    }
    bool Configured()const{return active_&&configured_;}
private:
    bool active_{},configured_{},pulse_{},sentCamera_{};
    unsigned sequence_{},tries_{},uvcSequence_{};std::uint64_t next_{};
    std::uint8_t registers_[8]{0,0,0,0,0x80,0,0x40,0};
};
}
