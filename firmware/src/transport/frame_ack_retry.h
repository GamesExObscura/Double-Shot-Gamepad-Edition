// SPDX-License-Identifier: MIT
#pragma once
#include <stdint.h>
// Caller serializes access. Tickets are checked again under the wire mutex,
// so a retry captured before reset cannot be queued after a new STREAM_READY.
class FrameAckRetry {
public:
    struct Ticket {uint32_t generation{},sequence{};bool retry{};};
    static constexpr uint64_t RetryUs=20'000;
    void Reset(){++generation_;pending_=false;attempts_=0;}
    void Complete(uint32_t sequence,uint64_t now){sequence_=sequence;due_=now;attempts_=0;pending_=true;}
    void Accepted(uint32_t sequence){if(pending_&&int32_t(sequence-sequence_)>0)pending_=false;}
    bool Take(uint64_t now,Ticket& ticket){
        if(!pending_||now<due_)return false;
        ticket={generation_,sequence_,attempts_++!=0};due_=now+RetryUs;return true;
    }
    bool Current(const Ticket& ticket)const{return pending_&&ticket.generation==generation_&&ticket.sequence==sequence_;}
private:
    uint64_t due_{};uint32_t generation_{},sequence_{},attempts_{};bool pending_{};
};
