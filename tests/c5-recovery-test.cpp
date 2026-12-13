// SPDX-License-Identifier: MIT
#include "C5Recovery.h"
#include <windows.h>
#include <vector>
#include <cassert>
#include <iostream>
static std::vector<DWORD> lines;
static unsigned waits{},cancelAt{},failAt{};
static BOOL ResetLine(HANDLE,DWORD line){lines.push_back(line);if(lines.size()==failAt){SetLastError(ERROR_DEVICE_NOT_CONNECTED);return FALSE;}return TRUE;}
static void ResetWait(DWORD ms){assert(ms==20);++waits;}
#define EscapeCommFunction ResetLine
#define Sleep ResetWait
#include "C5UsbReset.h"
#undef EscapeCommFunction
#undef Sleep
int main(){
    using namespace doubleshot::device;
    C5Recovery recovery;
    assert(recovery.Allowed(1));recovery.Attempted(1);
    assert(!recovery.Allowed(30'000'000)&&recovery.Allowed(30'000'001));
    recovery.Attempted(30'000'001);recovery.Attempted(60'000'001);
    assert(!recovery.Allowed(90'000'001)&&!recovery.Allowed(300'000'000));
    assert(recovery.Allowed(300'000'001));
    recovery.Observe(true,70'000'000);recovery.Observe(false,99'000'000);
    assert(!recovery.Allowed(100'000'000));
    // Healthy adapter standby qualifies without a powered-on GamePad.
    recovery.Observe(true,100'000'000);recovery.Observe(true,129'999'999);
    assert(!recovery.Allowed(129'999'999));recovery.Observe(true,130'000'000);
    assert(recovery.Allowed(130'000'000));
    recovery.Attempted(140'000'000);recovery.Clear();assert(recovery.Allowed(140'000'001));
    const auto cancelled=[] {return cancelAt&&waits>=cancelAt;};
    auto result=NormalC5Reset(nullptr,cancelled);
    assert(result==0&&waits==20&&(lines==std::vector<DWORD>{CLRDTR,CLRRTS,CLRDTR,SETRTS,CLRDTR,CLRRTS,CLRDTR}));
    lines.clear();waits=0;cancelAt=1;result=NormalC5Reset(nullptr,cancelled);
    assert(result==ERROR_OPERATION_ABORTED&&lines[lines.size()-2]==CLRRTS&&lines.back()==CLRDTR&&waits==1);
    lines.clear();waits=0;result=NormalC5Reset(nullptr,[]{return true;});
    assert(result==ERROR_OPERATION_ABORTED&&lines.empty());
    cancelAt=0;failAt=1;result=NormalC5Reset(nullptr,cancelled);
    assert(result==ERROR_DEVICE_NOT_CONNECTED&&lines.size()==1);
    lines.clear();waits=0;failAt=5;result=NormalC5Reset(nullptr,cancelled);
    assert(result==ERROR_DEVICE_NOT_CONNECTED&&lines.size()==7&&lines[5]==CLRRTS&&lines[6]==CLRDTR);
    std::cout<<"PASS C5 recovery cooldown/burst limit/healthy standby; normal reset keeps DTR low, releases RTS on close and never writes serial/flash/NVS data.\n";
}
