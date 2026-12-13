// SPDX-License-Identifier: MIT
#pragma once
#include <cstddef>
struct sockaddr {unsigned short family;char data[14];};
struct sockaddr_in {unsigned short family,port;unsigned address;char padding[8];};
int sendto(int,const void*,std::size_t,int,const sockaddr*,unsigned);
