// samp <outfile> <log> <start mark> <end mark> <hz> -- command...   Runs command, samples the guest's threads in the vita3k below it.
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <unistd.h>
#include <sys/uio.h>
#include <sys/wait.h>
#include <dirent.h>
#include <time.h>
#include <elf.h>
static pid_t pid;
static ssize_t rd(uint64_t a, void *b, size_t n){struct iovec l={b,n},r={(void*)a,n};return process_vm_readv(pid,&l,1,&r,1,0);}
static pid_t find(pid_t me){DIR*d=opendir("/proc");struct dirent*e;pid_t f=0;while((e=readdir(d))){int p=atoi(e->d_name);if(p<=0)continue;char s[300],c[300];
 snprintf(s,300,"/proc/%d/comm",p);FILE*h=fopen(s,"r");if(!h)continue;c[0]=0;fgets(c,300,h);fclose(h);if(strncmp(c,"vita3k",6))continue;
 pid_t q=p;while(q>1&&q!=me){snprintf(s,300,"/proc/%d/stat",q);h=fopen(s,"r");if(!h){q=0;break;}fgets(c,300,h);fclose(h);char*z=strrchr(c,')');int pp;char st;sscanf(z+1," %c %d",&st,&pp);q=pp;}
 if(q==me){f=p;break;}}closedir(d);return f;}
static int has(const char*log,const char*m){static char buf[1<<22];FILE*f=fopen(log,"r");if(!f)return 0;size_t n=fread(buf,1,sizeof buf-1,f);fclose(f);buf[n]=0;return strstr(buf,m)!=NULL;}
int main(int c,char**v){
 const char*out=v[1],*log=v[2],*m0=v[3],*m1=v[4];int hz=atoi(v[5]);const char*elf=getenv("ELF");
 struct stat{int x;};
 pid_t ch=fork();if(!ch){execvp(v[7],v+7);_exit(127);}
 // text head of the elf
 FILE*f=fopen(elf,"rb");Elf32_Ehdr eh;fread(&eh,sizeof eh,1,f);Elf32_Phdr ph;fseek(f,eh.e_phoff,0);fread(&ph,sizeof ph,1,f);
 uint32_t tva=ph.p_vaddr,tsz=ph.p_memsz;fclose(f);
 int st;while(!(pid=find(getpid()))){if(waitpid(ch,&st,WNOHANG)==ch){fprintf(stderr,"ended early\n");return 1;}usleep(300000);}
 fprintf(stderr,"vita3k %d\n",pid);sleep(5);
 while(!has(log,m0)){if(waitpid(ch,&st,WNOHANG)==ch){fprintf(stderr,"ended before start\n");return 1;}usleep(200000);}
 // maps
 char s[300];snprintf(s,300,"/proc/%d/maps",pid);f=fopen(s,"r");char l[600];struct{uint64_t a,b;char p[8];}mm[20000];int n=0;
 while(fgets(l,600,f)&&n<20000){sscanf(l,"%lx-%lx %7s",&mm[n].a,&mm[n].b,mm[n].p);n++;}fclose(f);
 uint64_t base=0;for(int i=0;i<n;){int j=i;while(j+1<n&&mm[j+1].a==mm[j].b)j++;if(mm[j].b-mm[i].a>=0xF0000000ull&&!base){
   for(int k=i;k<=j;k++){ // the mapping run may have neighbours: try candidates
     uint64_t b=mm[k].a;uint32_t w;if(rd(b+tva,&w,4)==4&&rd(b+tva+tsz-64,&w,4)==4&&mm[j].b-b>=0xF0000000ull){base=b;break;}}}
   i=j+1;}
 fprintf(stderr,"base %lx text %x+%x\n",base,tva,tsz);if(!base){waitpid(ch,&st,0);return 1;}
 uint64_t cand[256];int nc=0;static uint32_t buf[1<<20];
 for(int i=0;i<n;i++){if(mm[i].p[0]!='r'||mm[i].p[1]!='w'||mm[i].a>=base&&mm[i].a<base+(1ull<<32)||mm[i].b-mm[i].a>(1ull<<30))continue;
  for(uint64_t a=mm[i].a;a<mm[i].b;a+=(sizeof buf)-64){size_t z=mm[i].b-a;if(z>sizeof buf)z=sizeof buf;ssize_t g=rd(a,buf,z);if(g<64)continue;
   for(size_t k=0;k+16<=g/4;k+=4){uint32_t*r=buf+k;if(r[15]-tva<tsz&&r[14]-tva<tsz&&r[13]>=0x60000000&&r[13]<0xF0000000&&!(r[13]&3)&&r[13]-tva>=tsz&&nc<256){
     uint32_t w;if(rd(base+r[13],&w,4)==4)cand[nc++]=a+k*4;}}}}
 fprintf(stderr,"%d candidates\n",nc);
 f=fopen(out,"wb");fwrite(&nc,4,1,f);struct timespec ts={0,1000000000/hz};unsigned k=0;
 static uint8_t rec[64+8+12288];
 static int keep[256],score[256],moved[256];static uint32_t last[256];
 for(;;k++){if(k==100)for(int z=0;z<3;z++){int b=-1;for(int i=0;i<nc;i++)if(!keep[i]&&moved[i]>10&&(b<0||score[i]>score[b]))b=i;if(b>=0){keep[b]=1;fprintf(stderr,"keep %d score %d moved %d\n",b,score[b],moved[b]);}}
  nanosleep(&ts,0);if(k%200==199&&(has(log,m1)||waitpid(ch,&st,WNOHANG)==ch))break;
  for(int i=0;i<nc;i++){if(k>=100&&!keep[i])continue;
   uint32_t r[16];if(rd(cand[i],r,64)!=64)continue;struct timespec t;clock_gettime(CLOCK_MONOTONIC,&t);
   uint32_t h[2]={i,(uint32_t)(t.tv_sec*1000000+t.tv_nsec/1000)};memcpy(rec,h,8);memcpy(rec+8,r,64);memset(rec+72,0,12288);
   ssize_t g=rd(base+r[13],rec+72,12288);if(g<0)for(int q=0;q<12288;q+=1024)if(rd(base+r[13]+q,rec+72+q,1024)<0)break;
   uint32_t r2;rd(cand[i]+52,&r2,4);if(r2!=r[13])continue;
   if(k<100){uint32_t*w=(uint32_t*)(rec+72);for(int q=0;q<3072;q++)score[i]+=w[q]-tva<tsz;moved[i]+=last[i]!=r[15];last[i]=r[15];continue;}
   fwrite(rec,sizeof rec,1,f);}}
 fclose(f);fprintf(stderr,"%u ticks\n",k);waitpid(ch,&st,0);return 0;}
