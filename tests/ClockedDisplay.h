// SPDX-License-Identifier: MIT
#pragma once
#include <cstdint>
#include <deque>
#include <stdexcept>
// Test-only C5 stress model: format slots at 59.94 Hz, 16ms of frame-dispatch
// service including send pressure, then completion feedback. The firmware's
// PC chunk offsets end at 11ms; this deliberately stresses longer dispatch.
// A hold occupies the slot when ingress is late.
// It measures unique pictures, not the repeated format/hold clock.
class ClockedDisplay {
public:
    static constexpr std::uint64_t Period=16683,Dispatch=16000;
    void Reset(std::uint64_t now){next_=now+3000;completion_=0;incoming_.clear();active_=false;}
    template<class Complete,class Present> void Advance(std::uint64_t now,Complete complete,Present present){
        if(!next_)Reset(now);
        for(;;){
            if(completion_&&completion_<=now&&completion_<=next_){
                complete(sequence_,completion_);completion_=0;active_=false;continue;
            }
            if(next_>now)break;
            if(!incoming_.empty()){
                sequence_=incoming_.front();incoming_.pop_front();active_=true;
                completion_=next_+Dispatch;present(sequence_,next_);++pictures_;
            }else ++holds_;
            next_+=Period;
        }
    }
    void Arrive(std::uint32_t sequence){
        if(incoming_.size()+unsigned(active_)>=3)throw std::runtime_error("simulated C5 record pool overflow");
        incoming_.push_back(sequence);
    }
    unsigned Pictures()const{return pictures_;}
    unsigned Holds()const{return holds_;}
private:
    std::uint64_t next_{},completion_{};std::uint32_t sequence_{};
    std::deque<std::uint32_t> incoming_;bool active_{};unsigned pictures_{},holds_{};
};
