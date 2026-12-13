// SPDX-License-Identifier: MIT
// Standalone physical-camera receive/preview. No emulator, NFC, pairing or flash.
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include "DeviceIpc.h"
#include "DeviceProtocol.h"
#include "AccessoryWire.h"
#include "CameraCheckWire.h"
#include "CameraReceiveQueue.h"
#include "CameraPreview.h"
#include "StockCamera.h"
#include "GamePadCameraDecoder.h"
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <string>
#include <vector>
#include <atomic>
#include <thread>
namespace d=doubleshot::device;
namespace a=doubleshot::accessory;
namespace c=doubleshot::camera;
struct File {HANDLE handle=INVALID_HANDLE_VALUE;~File(){if(handle!=INVALID_HANDLE_VALUE)CloseHandle(handle);}};
std::vector<std::uint32_t> preview;
doubleshot::camera_check::PreviewSurface previewSurface;
doubleshot::camera_check::PreviewContinuity continuity;
unsigned paintErrors{};
LRESULT CALLBACK CameraWindow(HWND w,UINT m,WPARAM p,LPARAM l){
    if(m==WM_CLOSE){DestroyWindow(w);return 0;}
    if(m==WM_DESTROY){PostQuitMessage(0);return 0;}
    if(m==WM_ERASEBKGND)return 1;
    if(m==WM_PAINT){PAINTSTRUCT ps{};auto dc=BeginPaint(w,&ps);RECT r{};GetClientRect(w,&r);
        if(!previewSurface.Paint(dc,r.right,r.bottom,preview,c::Width,c::Height,continuity.recovering))++paintErrors;
        EndPaint(w,&ps);return 0;}
    return DefWindowProcW(w,m,p,l);
}
void Pixels(const c::Frame& f){
    preview.resize(c::Width*c::Height);const auto clamp=[](int v){return unsigned(std::clamp(v,0,255));};
    for(unsigned y=0;y<c::Height;++y)for(unsigned x=0;x<c::Width;++x){
        const int lum=int(f[y*c::Width+x])-16;const auto uv=c::Width*c::Height+(y/2)*c::Width+(x&~1u);
        const int u=int(f[uv])-128,v=int(f[uv+1])-128;
        preview[y*c::Width+x]=(clamp((298*lum+409*v+128)>>8)<<16)|(clamp((298*lum-100*u-208*v+128)>>8)<<8)|clamp((298*lum+516*u+128)>>8);
    }
}
void Bitmap(const std::filesystem::path& p){
    BITMAPFILEHEADER file{};BITMAPINFOHEADER info{};file.bfType=0x4d42;file.bfOffBits=sizeof(file)+sizeof(info);file.bfSize=file.bfOffBits+DWORD(preview.size()*4);
    info.biSize=sizeof(info);info.biWidth=c::Width;info.biHeight=-int(c::Height);info.biPlanes=1;info.biBitCount=32;info.biCompression=BI_RGB;
    std::ofstream out(p,std::ios::binary);out.write(reinterpret_cast<const char*>(&file),sizeof(file));out.write(reinterpret_cast<const char*>(&info),sizeof(info));out.write(reinterpret_cast<const char*>(preview.data()),std::streamsize(preview.size()*4));
    if(!out)throw std::runtime_error("Cannot save camera image");
}
int wmain(int argc,wchar_t** argv){
    try{
        if(argc<4){std::cerr<<"Usage: GamePadCameraCheck.exe COM3 <result folder> <seconds 10..120> [--headless]\n       GamePadCameraCheck.exe --replay-annexb <generated fixture.h264> <result folder>\n";return 2;}
        const bool replay=std::wstring_view(argv[1])==L"--replay-annexb";
        const bool replayPackets=std::wstring_view(argv[1])==L"--replay-packets";
        const auto directory=std::filesystem::path(replay||replayPackets?argv[3]:argv[2]);std::filesystem::create_directories(directory);
        if(FAILED(CoInitializeEx(nullptr,COINIT_MULTITHREADED))||FAILED(MFStartup(MF_VERSION)))throw std::runtime_error("Windows camera decoder initialization failed");
        struct Media{~Media(){MFShutdown();CoUninitialize();}} media;
        c::Decoder codec;
        if(replay){
            std::ifstream in(argv[2],std::ios::binary);std::vector<std::uint8_t> bytes((std::istreambuf_iterator<char>(in)),{});
            auto frame=codec.Feed(bytes,1'000'000);if(!frame)throw std::runtime_error("Generated Annex B replay did not decode");
            Pixels(*frame);Bitmap(directory/L"generated-fixture.bmp");
            std::cout<<"PASS generated Annex-B decode/BMP output only; no physical camera claim.\n";return 0;
        }
        if(replayPackets){
            std::ifstream file(argv[2],std::ios::binary);unsigned packets=0,complete=0,decoded=0,reference=0,codecErrors=0,changed=0;
            a::CameraAssembly assembly;c::StockFramer stock;std::array<std::uint8_t,8> options{};std::unique_ptr<c::Frame> previous;
            while(file){
                unsigned bytes{};file.read(reinterpret_cast<char*>(&bytes),4);if(!file)break;
                if(bytes<16||bytes>2048)throw std::runtime_error("Replay packet size invalid");
                std::vector<std::uint8_t> packet(bytes);file.read(reinterpret_cast<char*>(packet.data()),bytes);if(!file)throw std::runtime_error("Replay packet truncated");
                ++packets;a::VideoHeader h;if(!a::CameraPacket(packet.data(),bytes,h))throw std::runtime_error("Invalid recorded physical camera header");
                const auto now=1'000'000ull+std::uint64_t(packets)*1000;
                stock.Packet(h.seq);if(h.begin)std::copy_n(packet.begin()+8,8,options.begin());
                assembly.Feed(packet.data(),bytes,now,[&](const auto* data,unsigned n,const auto* ends,unsigned chunks,std::uint32_t){
                    ++complete;const auto framed=stock.Frame(std::span(data,n),std::span(ends,chunks),options,now);
                    if(framed.empty()){++reference;return;}
                    if(auto frame=codec.Feed(framed,now)){
                        if(!previous||*previous!=*frame)++changed;++decoded;previous=std::move(frame);
                    }else if(codec.State()==c::Decoder::Status::Rejected)++codecErrors;
                });
            }
            std::ofstream result(directory/L"replay-result.json");result<<"{\n  \"RecordedPhysicalPackets\": "<<packets<<",\n  \"CompleteFrames\": "<<complete<<",\n  \"DecodedFrames\": "<<decoded<<",\n  \"ChangedFrames\": "<<changed<<",\n  \"MissingReferenceFrames\": "<<reference<<",\n  \"CodecErrors\": "<<codecErrors<<",\n  \"LiveHardwareVideoPass\": false\n}\n";
            std::cout<<"Physical packet replay: packets="<<packets<<" complete="<<complete<<" decoded="<<decoded<<" changed="<<changed<<" missing_reference="<<reference<<" codec_errors="<<codecErrors<<". Existing loss preserved; no live-video pass.\n";
            return decoded>=2&&changed>=2?0:3;
        }
        const std::wstring port=argv[1];if(port.size()<4||port.size()>8||!port.starts_with(L"COM")||port.find_first_not_of(L"0123456789",3)!=std::wstring::npos)throw std::runtime_error("Select a COM port");
        const unsigned seconds=std::clamp(unsigned(std::stoul(argv[3])),10u,120u);
        const bool headless=argc>4&&std::wstring_view(argv[4])==L"--headless";
        File serial;serial.handle=CreateFileW((L"\\\\.\\"+port).c_str(),GENERIC_READ|GENERIC_WRITE,0,nullptr,OPEN_EXISTING,0,nullptr);
        if(serial.handle==INVALID_HANDLE_VALUE)throw std::runtime_error("Cannot open adapter (Windows "+std::to_string(GetLastError())+"). Close private Cemu, DoubleShot and its bridge worker, then retry.");
        DCB config{sizeof(config)};if(!GetCommState(serial.handle,&config))throw std::runtime_error("Serial state unavailable");
        config.BaudRate=921600;config.ByteSize=8;config.Parity=NOPARITY;config.StopBits=ONESTOPBIT;config.fDtrControl=DTR_CONTROL_ENABLE;config.fRtsControl=RTS_CONTROL_DISABLE;
        if(!SetCommState(serial.handle,&config))throw std::runtime_error("Serial configuration failed");
        COMMTIMEOUTS timeouts{};timeouts.ReadIntervalTimeout=MAXDWORD;timeouts.ReadTotalTimeoutMultiplier=MAXDWORD;timeouts.ReadTotalTimeoutConstant=20;timeouts.WriteTotalTimeoutConstant=1000;
        if(!SetCommTimeouts(serial.handle,&timeouts))throw std::runtime_error("Serial timeout configuration failed");
        std::ofstream firmware(directory/L"firmware.log");std::ofstream packets(directory/L"camera-packets.bin",std::ios::binary);
        std::ofstream events(directory/L"events.csv");events<<"event,arrival_us,processed_us,value,detail\n";
        std::ofstream packetTiming(directory/L"packets.csv");packetTiming<<"sequence,camera_tsf,usb_arrival_us,processed_us,bytes,begin,end\n";
        std::ofstream frameTiming(directory/L"frames.csv");frameTiming<<"frame,camera_tsf,usb_arrival_us,decoded_us,changed,gap_us\n";
        unsigned id=0,hello=0,caps=0,acks=0,errors=0,packetCount=0,assembled=0,decoded=0,rejected=0,profileMissing=0,packetBytes=0,referenceDrops=0,changed=0;
        bool connected=false,quit=false;std::array<std::uint8_t,8> extended{};a::Assembly fragments;a::CameraAssembly frames;c::StockFramer framer;
        doubleshot::camera_check::ReceiveQueue incoming;
        std::atomic_uint readError{},recordErrors{};std::atomic_ullong receivedBytes{};
        std::uint64_t firstFrame{},lastFrame{},maxFrameGap{},arrival{},maxProcessDelay{};std::unique_ptr<c::Frame> previousFrame;
        unsigned sequenceGaps{},missingPackets{},previousSequence{};bool haveSequence=false;
        const auto send=[&](unsigned mask){
            const auto record=doubleshot::camera_check::CaptureRecord(++id,mask);
            DWORD wrote{};if(!WriteFile(serial.handle,record.data(),DWORD(record.size()),&wrote,nullptr)||wrote!=record.size())throw std::runtime_error("Camera request USB write failed");
        };
        HWND window{};
        if(!headless){WNDCLASSW cls{};cls.lpfnWndProc=CameraWindow;cls.hInstance=GetModuleHandleW(nullptr);cls.lpszClassName=L"DoubleShotPrivateCameraCheck";RegisterClassW(&cls);
            window=CreateWindowW(cls.lpszClassName,L"DoubleShot physical GamePad camera test",WS_OVERLAPPEDWINDOW,CW_USEDEFAULT,CW_USEDEFAULT,680,540,nullptr,nullptr,cls.hInstance,nullptr);ShowWindow(window,SW_SHOWNORMAL);}
        const auto started=d::Now();auto nextCapture=started,nextReport=started;
        std::cout<<"Physical GamePad camera-only test, probe18 (media wakeup, buffered preview). No emulator or NFC commands.\nTurn the paired GamePad on; move the camera toward an object.\n"<<std::flush;
        auto consume=[&](const d::Record& r){
            const auto now=d::Now();maxProcessDelay=std::max(maxProcessDelay,now>=arrival?now-arrival:0);
            if(r.type==0x10&&r.payload.size()==8){hello=a::Le16(r.payload.data());caps=a::Le16(r.payload.data()+2);events<<"hello,"<<arrival-started<<','<<now-started<<','<<hello<<','<<caps<<'\n';}
            else if(r.type==0x11&&r.payload.size()==4){const bool ready=r.payload[0]!=0;if(connected!=ready)events<<"ready,"<<arrival-started<<','<<now-started<<','<<ready<<",0\n";connected=ready;}
            else if(r.type==a::FragmentRecord){a::Message m;if(!fragments.Feed(r.payload.data(),unsigned(r.payload.size()),d::Now(),m))return;
                if(r.payload[1]==unsigned(a::Kind::Rpc)&&m.size>=4&&m.data[0]==1){++acks;const unsigned error=a::Le16(m.data.data()+2);if(error)++errors;events<<"capture_ack,"<<arrival-started<<','<<d::Now()-started<<','<<error<<','<<connected<<'\n';}
                if(r.payload[1]!=unsigned(a::Kind::Camera))return;++packetCount;
                if(packetBytes+m.size+4<=16*1024*1024){unsigned n=m.size;packets.write(reinterpret_cast<char*>(&n),4);packets.write(reinterpret_cast<char*>(m.data.data()),n);packetBytes+=n+4;}
                a::VideoHeader h;if(!a::CameraPacket(m.data.data(),m.size,h)){framer.Reset();return;}
                packetTiming<<h.seq<<','<<h.stamp<<','<<arrival-started<<','<<d::Now()-started<<','<<m.size<<','<<h.begin<<','<<h.end<<'\n';
                if(haveSequence){const auto distance=(unsigned(h.seq)-previousSequence)&1023u;if(distance>1&&distance<512){++sequenceGaps;missingPackets+=distance-1;events<<"sequence_gap,"<<arrival-started<<','<<d::Now()-started<<','<<distance-1<<','<<h.seq<<'\n';}}
                previousSequence=h.seq;haveSequence=true;
                framer.Packet(h.seq);if(h.begin)std::copy_n(m.data.begin()+8,8,extended.begin());
                frames.Feed(m.data.data(),m.size,d::Now(),[&](const auto* data,unsigned n,const auto* ends,unsigned count,std::uint32_t){
                    ++assembled;
                    if(assembled<=3){const auto name=L"camera-"+std::to_wstring(assembled);
                        std::ofstream raw(directory/(name+L".vcl"),std::ios::binary);raw.write(reinterpret_cast<const char*>(data),n);
                        std::ofstream meta(directory/(name+L".txt"));meta<<"bytes="<<n<<" chunks="<<count<<" extended_hex="<<std::hex;for(auto b:extended)meta<<unsigned(b/16)<<unsigned(b%16);meta<<'\n';}
                    std::vector<std::uint8_t> wire(data,data+n);
                    if(c::ReadStockOptions(extended).valid)wire=framer.Frame(std::span(data,n),std::span(ends,count),extended,d::Now());
                    else if(!c::Inspect(wire).valid){++profileMissing;return;}
                    if(wire.empty()){++referenceDrops;return;}
                    if(auto frame=codec.Feed(wire,d::Now())){
                        const auto at=d::Now();if(!firstFrame)firstFrame=at;
                        const auto gap=lastFrame?at-lastFrame:0;maxFrameGap=std::max(maxFrameGap,gap);lastFrame=at;
                        const bool different=!previousFrame||*previousFrame!=*frame;if(different)++changed;
                        if(continuity.Frame(at))events<<"recovered,"<<arrival-started<<','<<at-started<<','<<gap<<",0\n";
                        frameTiming<<decoded+1<<','<<h.stamp<<','<<arrival-started<<','<<at-started<<','<<different<<','<<gap<<'\n';
                        ++decoded;Pixels(*frame);previousFrame=std::move(frame);
                        if(decoded<=3)Bitmap(directory/(L"image-"+std::to_wstring(decoded)+L".bmp"));if(window)InvalidateRect(window,nullptr,FALSE);
                    }
                    else if(codec.State()==c::Decoder::Status::Rejected)++rejected;
                });
            }
        };
        std::jthread reader([&](std::stop_token stop){
            d::Decoder parser;
            while(!stop.stop_requested()){
                std::array<std::uint8_t,4096> buffer{};DWORD n{};
                if(!ReadFile(serial.handle,buffer.data(),DWORD(buffer.size()),&n,nullptr)){readError=GetLastError();return;}
                receivedBytes+=n;
                parser.Feed(std::span(buffer).first(n),[&](const auto& r){incoming.Push(r,d::Now());},[&](auto text){firmware.write(reinterpret_cast<const char*>(text.data()),text.size());});
                recordErrors=parser.errors;
            }
        });
        const auto drain=[&]{
            if(readError)throw std::runtime_error("Camera USB reader failed: Windows "+std::to_string(readError.load()));
            d::Record record;unsigned processed=0;
            while(processed++<128&&incoming.Pop(record,&arrival))consume(record);
        };
        while(!quit&&d::Now()-started<std::uint64_t(seconds)*1'000'000){
            auto now=d::Now();if(connected&&now>=nextCapture){send(2);events<<"capture_request,"<<now-started<<','<<d::Now()-started<<",2,0\n";nextCapture=now+1'000'000;}
            drain();
            if(continuity.Tick(d::Now())){
                events<<"recovering,"<<d::Now()-started<<','<<d::Now()-started<<",750000,0\n";
                if(window)InvalidateRect(window,nullptr,FALSE);
            }
            MSG message{};while(PeekMessageW(&message,nullptr,0,0,PM_REMOVE)){if(message.message==WM_QUIT)quit=true;TranslateMessage(&message);DispatchMessageW(&message);}
            if(now>=nextReport){std::cout<<"connected="<<connected<<" protocol="<<hello<<" caps="<<caps<<" capture_acks="<<acks<<" errors="<<errors<<" camera_packets="<<packetCount<<" frames="<<assembled<<" decoded="<<decoded<<" changed="<<changed<<" missing_reference="<<referenceDrops<<" decode_rejections="<<rejected<<" windows_queue_drops="<<incoming.Dropped()<<'\n'<<std::flush;nextReport=now+2'000'000;}
            Sleep(1);
        }
        send(0);const auto stopping=d::Now()+1'400'000;
        while(d::Now()<stopping){drain();Sleep(1);}
        reader.request_stop();reader.join();drain();
        if(window&&IsWindow(window))DestroyWindow(window);
        std::ofstream result(directory/L"result.json");result<<"{\n  \"PhysicalSource\": true,\n  \"Protocol\": "<<hello<<",\n  \"Capabilities\": "<<caps<<",\n  \"FirmwareHasCameraStartup\": "<<((caps&a::CapCameraStartup)?"true":"false")<<",\n  \"CaptureAcknowledgements\": "<<acks<<",\n  \"CaptureErrors\": "<<errors<<",\n  \"CameraPackets\": "<<packetCount<<",\n  \"AssembledFrames\": "<<assembled<<",\n  \"DecodedFrames\": "<<decoded<<",\n  \"UnknownProfileFrames\": "<<profileMissing<<",\n  \"DecodeRejections\": "<<rejected<<",\n  \"RecordErrors\": "<<recordErrors.load()<<",\n  \"WindowsDecodePassed\": "<<(decoded?"true":"false")<<",\n  \"UserConfirmedImage\": false,\n  \"CemuCameraPassed\": false\n}\n";
        std::cout<<(decoded?"Physical camera images decoded. Confirm the preview/image shows the object you aimed at.":"No physical camera image decoded. Keep this result folder for diagnosis.")<<'\n';
        std::ofstream timing(directory/L"timing.json");timing<<"{\n  \"ProbeRevision\": 18,\n  \"ChangedFrames\": "<<changed<<",\n  \"MissingReferenceFrames\": "<<referenceDrops<<",\n  \"WindowsQueueDrops\": "<<incoming.Dropped()<<",\n  \"WindowsQueuePeak\": "<<incoming.Peak()<<",\n  \"UsbReceivedBytes\": "<<receivedBytes.load()<<",\n  \"FirstFrameMs\": "<<(firstFrame?(firstFrame-started)/1000:0)<<",\n  \"LastFrameMs\": "<<(lastFrame?(lastFrame-started)/1000:0)<<",\n  \"MaxDecodedGapMs\": "<<maxFrameGap/1000<<",\n  \"SequenceGapEvents\": "<<sequenceGaps<<",\n  \"MissingCameraPackets\": "<<missingPackets<<",\n  \"MaxUsbProcessingDelayMs\": "<<maxProcessDelay/1000<<",\n  \"PreviewRecoveryEvents\": "<<continuity.recoveries<<",\n  \"PreviewPaintErrors\": "<<paintErrors<<",\n  \"HardwareSmoothVideoPassed\": false\n}\n";
        if(!(caps&a::CapCameraStartup))std::cout<<"Installed firmware lacks the corrected camera startup; matching camera firmware is required.\n";
        return decoded?0:3;
    }catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
}
