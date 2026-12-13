// SPDX-License-Identifier: MIT
#pragma once
#include "FreeRTOS.h"
#include <deque>
#include <vector>
#include <cstring>
struct FakeQueue {unsigned count,size;std::deque<std::vector<std::uint8_t>> data;};
using QueueHandle_t=FakeQueue*;
inline unsigned uxQueueSpacesAvailable(QueueHandle_t q){return q->count-unsigned(q->data.size());}
inline QueueHandle_t xQueueCreate(unsigned count,unsigned size){return new FakeQueue{count,size,{}};}
inline int xQueueSend(QueueHandle_t q,const void* p,unsigned wait){
    if(wait)throw "production enqueue unexpectedly blocked";
    if(q->data.size()>=q->count)return pdFALSE;
    const auto* bytes=static_cast<const std::uint8_t*>(p);q->data.emplace_back(bytes,bytes+q->size);return pdTRUE;
}
inline int xQueueReceive(QueueHandle_t q,void* p,unsigned){
    if(q->data.empty())return pdFALSE;std::memcpy(p,q->data.front().data(),q->size);q->data.pop_front();return pdTRUE;
}
