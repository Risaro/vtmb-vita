// samp <pid> <seconds> <out>: samples every thread of the process on the CPU clock, writes "tid ip" counts.
#define _GNU_SOURCE
#include <linux/perf_event.h>
#include <sys/syscall.h>
#include <sys/mman.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <dirent.h>
#include <stdint.h>
#include <time.h>
#define N 512
static int fd[N]; static struct perf_event_mmap_page *mp[N]; static uint64_t tl[N]; static int n;
int main(int c,char**v){ char p[64]; snprintf(p,64,"/proc/%s/task",v[1]); DIR*d=opendir(p); struct dirent*e; double secs=atof(v[2]);
 while((e=readdir(d))&&n<N){ int t=atoi(e->d_name); if(t<=0)continue;
  struct perf_event_attr a={.type=PERF_TYPE_SOFTWARE,.size=sizeof a,.config=PERF_COUNT_SW_TASK_CLOCK,.sample_period=250000,.sample_type=PERF_SAMPLE_IP|PERF_SAMPLE_TID,.exclude_kernel=1,.exclude_hv=1};
  int f=syscall(SYS_perf_event_open,&a,t,-1,-1,0); if(f<0){perror("open");continue;}
  void*m=mmap(0,4096*9,3,MAP_SHARED,f,0); if(m==MAP_FAILED){perror("mmap");close(f);continue;} fd[n]=f;mp[n++]=m; }
 FILE*o=fopen(v[3],"w"); struct timespec s,x; clock_gettime(CLOCK_MONOTONIC,&s);
 do{ usleep(10000); for(int i=0;i<n;i++){ uint64_t h=mp[i]->data_head; __sync_synchronize(); char*b=(char*)mp[i]+4096;
   while(tl[i]<h){ struct perf_event_header H; for(unsigned k=0;k<sizeof H;k++)((char*)&H)[k]=b[(tl[i]+k)%32768];
     if(H.type==PERF_RECORD_SAMPLE){ struct{uint64_t ip;uint32_t pid,tid;}r; for(unsigned k=0;k<16;k++)((char*)&r)[k]=b[(tl[i]+8+k)%32768]; fprintf(o,"%u %lx\n",r.tid,r.ip);} tl[i]+=H.size;}
   mp[i]->data_tail=tl[i]; } clock_gettime(CLOCK_MONOTONIC,&x);}while(x.tv_sec-s.tv_sec+(x.tv_nsec-s.tv_nsec)/1e9<secs);
 fclose(o); printf("%d threads\n",n); }
