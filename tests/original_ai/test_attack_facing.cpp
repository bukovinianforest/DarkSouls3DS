#include "gameplay/ai/original_hollow.h"
#include "probe_pack.h"
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
using namespace ds::gameplay;
static unsigned checks=0;
#define CHECK(x) do {++checks;if(!(x)){std::fprintf(stderr,"FAIL line %d: %s (%s)\n",__LINE__,#x,vm.error());return 1;}}while(0)
#include "test_attack_facing.inc"
int main() {
    const int result=testAttackFacing();
    std::printf("Source attack facing: %u checks, %d failures\n",checks,result?1:0);
    return result;
}
