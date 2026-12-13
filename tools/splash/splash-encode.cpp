// SPDX-License-Identifier: GPL-3.0-only
// Standalone asset builder; does not change the accepted streaming encoder.
#include "drh_encoder.h"
#include <fstream>
#include <iostream>
int main(int argc,char** argv){
 try {
  if(argc!=3)return 2;
  std::vector<uint8_t> pixels(toffee::video::I420_BYTES);
  std::ifstream in(argv[1],std::ios::binary);
  if(!in.read((char*)pixels.data(),pixels.size())||in.peek()!=EOF)return 3;
  ToffeeEncoder encoder("medium",1.0f,20);
  const auto picture=encoder.encode(pixels,true);
  std::ofstream out(argv[2],std::ios::binary);out.write((const char*)picture.data(),picture.size());
  if(!out)return 4;
  std::cout<<"Approved splash encoded as five native GamePad DRH chunks, QP20, bytes="<<picture.size()<<'\n';return 0;
 } catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
}
