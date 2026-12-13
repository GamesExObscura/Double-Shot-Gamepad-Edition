// SPDX-License-Identifier: MIT
#include "RawNfcScan.h"
#include <iostream>
#include <stdexcept>
#include <vector>
#include <string>
#include <source_location>
namespace a=doubleshot::accessory;
unsigned checks=0;
void Check(bool value,const std::source_location& at=std::source_location::current()){++checks;if(!value)throw std::runtime_error("raw NFC state-machine check "+std::to_string(checks)+" line="+std::to_string(at.line()));}
struct Fixture {
    a::RawNfcScan scan;std::uint64_t now=1'000'000;std::vector<std::uint8_t> sent;bool extended{};
    std::array<std::uint8_t,532> tag{};
    Fixture(){for(unsigned i=0;i<tag.size();++i)tag[i]=std::uint8_t(i*13+7);tag[0]=4;tag[3]=0x88^tag[0]^tag[1]^tag[2];tag[8]=tag[4]^tag[5]^tag[6]^tag[7];}
    bool Poll(){sent.clear();scan.Poll(now,[&](bool ext,const std::uint8_t* p,unsigned n){sent.assign(p,p+n);extended=ext;Check(ext?a::RawNfcRead(p,n):a::ReadOnlyNfc(p,n));return true;});return !sent.empty();}
    void Reply(std::vector<std::uint8_t> bytes={0},unsigned error=0){scan.Reply(error,bytes.data(),unsigned(bytes.size()),now);}
    void Init(){Check(scan.Begin(now));Check(Poll()&&!extended&&sent==std::vector<std::uint8_t>({0,1}));Reply();Check(!Poll());scan.Input(2,now);}
    void Receive(const std::uint8_t* bytes,unsigned n){Reply();Check(!Poll());now+=20'001;Check(Poll()&&extended&&sent==std::vector<std::uint8_t>({0x0b}));std::vector<std::uint8_t> result(3+n);a::PutBe16(result.data()+1,n);std::copy_n(bytes,n,result.begin()+3);Reply(result);}
    void Read(bool replaceUid=false,bool activationFirst=false){
        Init();Check(Poll()&&sent.size()==524&&sent[0]==0x0a&&sent[1]==1&&sent[12]==0x60&&a::Be16(sent.data()+10)==8);
        if(activationFirst){std::array<std::uint8_t,152> activation{};activation[2]=2;activation[6]=7;for(unsigned i=0;i<7;++i)activation[7+i]=tag[i<3?i:i+1];Receive(activation.data(),152);Check(Poll()&&sent[1]==0&&sent[12]==0x60);}
        const std::array<std::uint8_t,8> version{0,4,4,2,1,0,0x11,3};Receive(version.data(),8);
        for(unsigned part=0;part<5;++part){const auto bytes=part<4?128u:20u;
            Check(Poll()&&sent[1]==0&&sent[12]==0x3a&&sent[13]==part*32&&sent[14]==std::min(part*32+31,132u)&&a::Be16(sent.data()+10)==bytes);Receive(tag.data()+part*128,bytes);}
        Check(Poll()&&sent[12]==0x30&&sent[13]==0&&a::Be16(sent.data()+10)==16);
        auto first=tag;if(replaceUid)first[1]^=1;Receive(first.data(),16);
    }
    void Cleanup(){Check(Poll()&&!extended&&sent[0]==5);Reply();Check(Poll()&&extended&&sent[0]==0x0b);Reply();Check(Poll()&&!extended&&sent[0]==6);Reply();Check(!scan.Active());}
};
int main(){try{
    Fixture valid;valid.Read();std::array<std::uint8_t,532> out{};Check(!valid.scan.Take(out));Check(valid.Poll()&&valid.sent==std::vector<std::uint8_t>({6}));valid.Reply();Check(valid.scan.Take(out)&&out==valid.tag&&!valid.scan.Take(out));
    // Password/PACK pages are outside the returned532bytes; no synthetic tail.
    Check(out.size()==532);
    Fixture discovery;discovery.Read(false,true);Check(discovery.Poll()&&discovery.sent[0]==6);discovery.Reply();Check(discovery.scan.Take(out)&&out==discovery.tag);
    Fixture truncated;truncated.Init();Check(truncated.Poll());const std::array<std::uint8_t,8> goodVersion{0,4,4,2,1,0,0x11,3};truncated.Receive(goodVersion.data(),8);Check(truncated.Poll());truncated.Receive(truncated.tag.data(),126);Check(truncated.scan.Error()==a::Unsupported);truncated.Cleanup();Check(!truncated.scan.Take(out));
    Fixture changed;changed.Read(true);Check(changed.scan.Error()==a::Unsupported);changed.Cleanup();Check(!changed.scan.Take(out));
    Fixture wrong;wrong.Init();Check(wrong.Poll());wrong.Reply();wrong.now+=20001;Check(wrong.Poll());std::vector<std::uint8_t> version{0,0,8,0,4,4,2,1,0,0x0f,3};wrong.Reply(version);Check(wrong.scan.Error()==a::Unsupported);wrong.Cleanup();
    Fixture stale;Check(stale.scan.Begin(stale.now));Check(stale.Poll());stale.Reply();stale.scan.Input(2,stale.now-100001);Check(!stale.Poll());stale.scan.Input(0,stale.now);Check(!stale.Poll());stale.now+=12'000'001;Check(stale.Poll()&&stale.sent[0]==5);stale.Reply();Check(stale.Poll()&&stale.sent[0]==0x0b);stale.Reply();Check(stale.Poll()&&stale.sent[0]==6);stale.Reply();Check(!stale.scan.Active()&&!stale.scan.Take(out)&&stale.scan.Error()==a::Timeout);
    Fixture cancel;cancel.Init();Check(cancel.Poll()&&cancel.sent[0]==0x0a);Check(cancel.scan.Stop(cancel.now));Check(!cancel.Poll());cancel.Reply();cancel.Cleanup();Check(!cancel.scan.Take(out));
    Fixture rejected;rejected.Read();Check(rejected.Poll()&&rejected.sent[0]==6);rejected.Reply({15});Check(!rejected.scan.Take(out));rejected.now+=100001;rejected.Cleanup();Check(!rejected.scan.Take(out));
    // Allow only documented, exact-length read commands inside a zero-padded
    // pass-through envelope. A valid CRC/header cannot permit a tag write.
    Fixture wire;wire.Init();Check(wire.Poll());auto request=wire.sent;
    for(unsigned opcode=0;opcode<256;++opcode){request[12]=std::uint8_t(opcode);Check(a::RawNfcRead(request.data(),unsigned(request.size()))==(opcode==0x60));}
    request=wire.sent;request[523]=1;Check(!a::RawNfcRead(request.data(),524));request=wire.sent;request[10]=3;Check(!a::RawNfcRead(request.data(),524));
    for(unsigned n=0;n<524;++n)Check(!a::RawNfcRead(wire.sent.data(),n));
    Check(a::RpcTimeoutUs(a::Op::Nfc,wire.sent.data(),524)==2'000'000);
    std::cout<<"PASS "<<checks<<" raw NFC checks: synthetic532byte read, complete shutdown before delivery, version/UID/removal checks, stale init, timeout, ordered cancellation, rejected shutdown and write/auth/length/padding rejection. No hardware/tag-read claim.\n";
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
