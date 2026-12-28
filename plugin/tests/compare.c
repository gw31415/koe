// Compare two signed CLAP binaries without changing any audio device.
#include "host.h"
#include <stdlib.h>
#include <time.h>
#define BLOCKS 100000
static uint64_t times[2][BLOCKS];
static int cmp(const void *a,const void *b){
    uint64_t x=*(const uint64_t*)a,y=*(const uint64_t*)b;
    return (x>y)-(x<y);
}
int main(int argc,char **argv){
    if(argc!=3)return 2;
    TestHost hosts[]={open_plugin(argv[1]),open_plugin(argv[2])};
    int sizes[]={15,32,64,128,256};
    puts("frames,round,version,p50_ns,p95_ns,p99_ns,p999_ns,max_ns,late");
    for(unsigned period=0;period<5;period++){
        int n=sizes[period];
        for(int round=0;round<5;round++){
            const clap_plugin_t *p[]={instance(hosts[0]),instance(hosts[1])};
            int late[2]={0};
            float data[256],out[2][256];
            for(int block=-1000;block<BLOCKS;block++){
                for(int i=0;i<n;i++)data[i]=.3f*sinf((block*n+i)*.027f);
                for(int k=0;k<2;k++){
                    int j=k^((round+block)&1);
                    uint64_t t=clock_gettime_nsec_np(CLOCK_UPTIME_RAW);
                    int status=run_block(p[j],data,out[j],n,pair_events(4,2));
                    uint64_t dt=clock_gettime_nsec_np(CLOCK_UPTIME_RAW)-t;
                    assert(status==CLAP_PROCESS_CONTINUE);
                    if(block>=0){
                        times[j][block]=dt;
                        late[j]+=dt*48000>1000000000ULL*n;
                    }
                }
                assert(!memcmp(out[0],out[1],n*sizeof(float)));
            }
            for(int j=0;j<2;j++){
                release_instance(p[j]);
                uint64_t *t=times[j];
                qsort(t,BLOCKS,sizeof *t,cmp);
                printf("%d,%d,%d,%llu,%llu,%llu,%llu,%llu,%d\n",n,round,j,
                       t[49999],t[94999],t[98999],t[99899],t[99999],late[j]);
                fflush(stdout);
            }
        }
    }
    close_plugin(hosts[1]);close_plugin(hosts[0]);
}
