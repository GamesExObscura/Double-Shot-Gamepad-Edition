// SPDX-License-Identifier: MIT
#pragma once
#include <cstddef>
#include <cstdint>
void accessories_start();
bool accessories_submit(const std::uint8_t*,std::size_t,bool extended=false);
void accessories_poll(int command,const void* destination,unsigned& sequence,bool ready,std::uint8_t* uvc);
bool accessories_reply(const std::uint8_t*,unsigned);
bool accessories_ack(const std::uint8_t*,unsigned);
void accessories_receive(unsigned port,const std::uint8_t*,unsigned);
void accessories_stop_capture();
void accessories_prepare_uvc(std::uint8_t*,unsigned);
void accessories_uvc_reply(const std::uint8_t*,unsigned);
