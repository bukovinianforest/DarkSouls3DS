#include <cstdio>
void runAudioTests(const char*,int*,int*);
int main(int argc,char** argv) {
    int checks=0,failures=0;runAudioTests(argc>1?argv[1]:nullptr,&checks,&failures);
    std::printf("Audio owner: %d checks, %d failures\n",checks,failures);return failures?1:0;
}
