#include "../TrueSpecLab_Teensy40_v6_4_1/IdlePolicy.h"
#include <cassert>
int main(){
    IdlePolicy p; p.begin(100);
    assert(!p.observe(5099,false)); assert(p.observe(5100,false));
    p.begin(10000); for(uint32_t t=10000;t<=40000;t+=10)assert(!p.observe(t,true));
    assert(!p.observe(44999,false));assert(p.observe(45000,false));
    assert(!p.observe(45001,true));assert(!p.observe(50000,false));assert(p.observe(50001,false));
    p.begin(0xfffffff0u);assert(!p.observe(0xfffffff0u+4999u,false));assert(p.observe(0xfffffff0u+5000u,false));
    p.begin(7);assert(!p.observe(8,false)); // post-wake restart, not old sleep time
}
