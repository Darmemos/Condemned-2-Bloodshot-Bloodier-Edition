#pragma once
// Optional local diagnostics. No packet contents or typed text.
#include <cstdio>
#include <cstdlib>
#include <chrono>
#include <atomic>
struct CombatRow { unsigned long long us; unsigned code,a,b,c; };
static_assert(sizeof(CombatRow)==24);
#ifdef _WIN32
// One buffered stream per translation unit. A crash may lose the final buffer.
static void combat(unsigned code,unsigned a=0,unsigned b=0,unsigned c=0){
    static FILE* const file=[]()->FILE*{
        auto path=_wgetenv(COMBAT_PATH);
        return path?_wfopen(path,L"wbx"):nullptr;
    }();
    if(!file)return;
    static std::atomic_uint count{};
    if(count.fetch_add(1,std::memory_order_relaxed)>=1000000)return;
    auto ticks=std::chrono::system_clock::now().time_since_epoch();
    CombatRow row={static_cast<unsigned long long>(std::chrono::duration_cast<std::chrono::microseconds>(ticks).count()),code,a,b,c};
    std::fwrite(&row,sizeof(row),1,file);
    if(code==1 || count.load(std::memory_order_relaxed)%64==0)std::fflush(file);
}
#else
static void combat(unsigned, unsigned = 0, unsigned = 0, unsigned = 0) {}
#endif
