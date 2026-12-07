#include <cstring>
void testStreamingSaturation(const char*,bool);
int main(int argc,char**argv) {
    if(argc<2 || argc>3)return 2;
    testStreamingSaturation(argv[1],argc<3 || std::strcmp(argv[2],"--expect-starved"));
}
