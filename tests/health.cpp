#include "health.h"
#include <cassert>
#include <cstdio>
#include <cstdlib>
int main(int argc,char** argv){
 health::Trend tr;
 for (int i=0;i<21;i++)tr.sample(i*30000ull,2500000+(i>10?500000:0));
 assert(!tr.sustained);
 tr.sample(900000,3000000);assert(tr.count==1 && !tr.sustained);
 tr={};
 for(int i=0;i<21;i++)tr.sample(i*30000ull,2500000+i*600);
 assert(tr.growth==11 && tr.sustained);
 tr.sample(601000,3000000);assert(tr.growth==11);
 health::riding(true);health::riding(true);assert(health::phase==1);
 health::riding(false);assert(health::phase==2);
 for(int j=1;j<argc;j++){
   FILE* f=fopen(argv[j],"r");assert(f);
   tr={}; unsigned long long ms; long long kib;
   int alerts=0;
   while(fscanf(f,"%llu %lld",&ms,&kib)==2){
     if(ms<120000)continue;
     tr.sample(ms,kib);
     if(tr.sustained)alerts++;
   }
   fclose(f);
   printf("%s %d matching readings, growth %d MiB, count %u\n",argv[j],alerts,tr.growth,tr.count);
 }
 puts("PASS fixed window, spike, gap, threshold, phase");
}
