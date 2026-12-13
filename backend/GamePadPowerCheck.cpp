// SPDX-License-Identifier: MIT
// Observe firmware HELLO/readiness only. No video, pairing or accessory commands.
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include "DeviceProtocol.h"
#include <windows.h>
#include <fstream>
#include <filesystem>
#include <iostream>
int wmain(int argc,wchar_t** argv){
    if(argc!=4)return 2;
    HANDLE serial=INVALID_HANDLE_VALUE;
    try{
        const std::wstring port=argv[1];
        if(!port.starts_with(L"COM")||port.size()<4||port.find_first_not_of(L"0123456789",3)!=port.npos)throw std::runtime_error("Select a COM port");
        const auto directory=std::filesystem::path(argv[2]);std::filesystem::create_directories(directory);
        const auto seconds=std::clamp(unsigned(std::stoul(argv[3])),5u,240u);
        serial=CreateFileW((L"\\\\.\\"+port).c_str(),GENERIC_READ|GENERIC_WRITE,0,nullptr,OPEN_EXISTING,0,nullptr);
        if(serial==INVALID_HANDLE_VALUE)throw std::runtime_error("Cannot open C5 (Windows "+std::to_string(GetLastError())+"). Close private emulators/DoubleShot before this standalone check.");
        DCB config{sizeof(config)};if(!GetCommState(serial,&config))throw std::runtime_error("Serial state unavailable");
        config.BaudRate=921600;config.ByteSize=8;config.Parity=NOPARITY;config.StopBits=ONESTOPBIT;config.fDtrControl=DTR_CONTROL_ENABLE;config.fRtsControl=RTS_CONTROL_DISABLE;
        if(!SetCommState(serial,&config))throw std::runtime_error("Serial setup failed");
        COMMTIMEOUTS timeout{MAXDWORD,MAXDWORD,20,0,0};if(!SetCommTimeouts(serial,&timeout))throw std::runtime_error("Serial timeouts failed");
        std::ofstream events(directory/L"power-events.csv");events<<"event,elapsed_ms,value,detail\n";
        unsigned protocol{},caps{},hellos{},boot{},boots{},readyEdges{},offEdges{},records{};bool ready=false,pairing=false;bool haveBoot=false;
        doubleshot::device::Decoder parser;const auto start=GetTickCount64();
        std::cout<<"Readiness-only power test. No pairing/NFC/camera/mic commands are sent.\nTurn the paired GamePad ON, then OFF. Wait45seconds, then turn it ON again.\n"<<std::flush;
        while(GetTickCount64()-start<seconds*1000ull){
            std::array<std::uint8_t,4096> bytes{};DWORD n{};if(!ReadFile(serial,bytes.data(),DWORD(bytes.size()),&n,nullptr))throw std::runtime_error("USB read failed: Windows "+std::to_string(GetLastError()));
            parser.Feed(std::span(bytes).first(n),[&](const auto& r){
                ++records;const auto at=GetTickCount64()-start;
                if(r.type==0x10&&r.payload.size()==8){
                    protocol=unsigned(r.payload[0])|(unsigned(r.payload[1])<<8);caps=unsigned(r.payload[2])|(unsigned(r.payload[3])<<8);++hellos;
                    const auto value=doubleshot::device::Read32(r.payload.data()+4);
                    if(!haveBoot||value!=boot){boot=value;++boots;haveBoot=true;events<<"boot,"<<at<<','<<boot<<','<<caps<<'\n';std::cout<<"Firmware protocol="<<protocol<<" caps="<<caps<<" boot_event="<<boots<<'\n'<<std::flush;}
                }else if(r.type==0x11&&r.payload.size()==4){
                    pairing=r.payload[1]!=0;const bool current=r.payload[0]!=0;
                    if(current!=ready){ready=current;if(ready)++readyEdges;else ++offEdges;events<<"ready,"<<at<<','<<ready<<','<<pairing<<'\n';std::cout<<(ready?"GamePad connected automatically":"GamePad off/disconnected; adapter waiting")<<'\n'<<std::flush;}
                }
            });
        }
        CloseHandle(serial);serial=INVALID_HANDLE_VALUE;
        const bool passed=protocol==6&&(caps&128)&&readyEdges>=2&&offEdges>=1&&boots==1&&!pairing&&!parser.errors;
        std::ofstream result(directory/L"result.json");result<<"{\n  \"Protocol\": "<<protocol<<",\n  \"Capabilities\": "<<caps<<",\n  \"HelloRecords\": "<<hellos<<",\n  \"BootEvents\": "<<boots<<",\n  \"ReadyTransitions\": "<<readyEdges<<",\n  \"OffTransitions\": "<<offEdges<<",\n  \"RecordErrors\": "<<parser.errors<<",\n  \"PairingModeAtEnd\": "<<(pairing?"true":"false")<<",\n  \"PowerCycleMeasurementsPassed\": "<<(passed?"true":"false")<<",\n  \"VideoOrEmulatorTested\": false\n}\n";
        std::cout<<"Saved power readiness results. "<<(passed?"Measured repeated power-on recovery with unchanged boot identity.":"Full power-cycle criteria not yet met; review the saved events.")<<'\n';
        return hellos?0:3;
    }catch(const std::exception& e){if(serial!=INVALID_HANDLE_VALUE)CloseHandle(serial);std::cerr<<e.what()<<'\n';return 1;}
}
