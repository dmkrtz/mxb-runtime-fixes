"""Exercise the status paths against fake dependencies, without running a game or modifying code in memory."""
import os,subprocess,tempfile
from pathlib import Path
src=Path(__file__).resolve().parents[1]/'src'
def section(name,start,stop):
 s=(src/name).read_text(encoding="utf-8")
 i=s.index(start)
 return s[i:s.index(stop,i)]
code=r'''
#include "common.h"
#include <cassert>
#include <cstring>
#include <cstdio>
void logf(const char*,...) {}
namespace fx {
std::string g_pluginsDir;
int cfgInt(const char*,const char*,int def){return def;}
using MH_STATUS=int;
constexpr int MH_OK=0,MH_ERROR_ENABLED=1;
int MH_EnableHook(void*) {assert(false);return 1;}
void MH_DisableHook(void*) {assert(false);}
'''
code+=section("plugin.cpp","std::string knownFixPlugin()", "namespace {")
code+=section("plugin.cpp","bool setLive(Module&","void pass(")
code+='''
}
namespace crashfix {
struct Found {bool fixedAlready; std::vector<int> spans; std::string why;};
struct Fix {bool ownFix=false; std::vector<int> spans; Found find(){return {false,{1},""};}} fake;
Fix* fixOf(fx::Module&){return &fake;}
bool owns(const fx::Module&){return true;}
bool applied=false;
bool written(const fx::Module&){return applied;}
'''
code+=section('fix_crash.cpp','void install(fx::Module&','void toggled(')
code+='}\n'
code+=section('ui.cpp','bool isCrash(', 'void toggle(')
code+=r'''
static fx::Module failure={"test","","",true,crashfix::install,nullptr,0};
std::string g_lang,g_langSent;
std::atomic<bool> alerts{true};
void publish(){}
namespace fx {
int writes=0;
Module* modules(){return &failure;}
int moduleCount(){return 1;}
std::string previous;
std::string cfgStr(const char*,const char*,const char*){return previous;}
bool writable=true;
bool cfgSet(const char* section,const char*,const char* value){
 if(!writable)return false;
 if(!strcmp(section,"failed_check"))previous=value?value:"";
 else ++writes;
 return true;
}
}
'''
code+=section('ui.cpp','void onEvent(', '}  // namespace')
code+=r'''
std::atomic<int> errors{0};
int main(){
 assert(life::spawn([]{throw 7;},[]{++errors;}));
 for(int i=0;i<32;++i)assert(life::spawn([]{}));
 for(int i=0;i<500 && life::g_running;++i)Sleep(10);
 assert(errors==1 && !life::g_running);
 life::g_quit=true;
 assert(!life::spawn([]{}) && !life::g_running);
 life::g_quit=false;
 fx::g_pluginsDir=".";
 fx::Module normal={"crash_trainer_cleanup","","",true,crashfix::install,nullptr,0};
 assert(fx::setLive(normal,true) && normal.running);
 assert(!fx::activeNow(normal));
 crashfix::applied=true;
 assert(fx::activeNow(normal));
 assert(fx::setLive(normal,false) && fx::activeNow(normal));
 crashfix::applied=false;
 assert(!fx::activeNow(normal));
 assert(CreateDirectoryA("mxbfix.dlo",nullptr));
 assert(fx::knownFixPlugin().empty());
 assert(RemoveDirectoryA("mxbfix.dlo"));
 FILE* marker=fopen("mxbfix.dlo","wb");assert(marker);fclose(marker);
 fx::Module delegated={"crash_trainer_cleanup","","",true,crashfix::install,nullptr,0};
 assert(!fx::setLive(delegated,true));
 assert(!delegated.running && delegated.state==fx::kDelegated);
 assert(state(delegated)=="mxbfix.dlo present - protection unverified");
 crashfix::fake.ownFix=true;
 fx::Module own={"crash_anim_phase","","",true,crashfix::install,nullptr,0};
 assert(fx::setLive(own,true));
 own.failed=true;
 assert(!fx::setLive(own,true) && !fx::activeNow(own));
 auto send=[](const char* json){onEvent(0,json,nullptr);};
 send(R"({"type":"set","id":"test","value":true})");
 assert(failure.running && fx::writes==1);
 send(R"({"type":"set","id":"test"})");
 send(R"({"type":"set","id":"test","value":null})");
 send(R"({"type":"set","id":"test","value":falseX})");
 send(R"({"type":"set","id":"test","value":true,"value":false})");
 assert(failure.running && fx::writes==1);
 send(R"({"type":"set","id":"test","value":false})");
 assert(!failure.running && fx::writes==2);
 fx::writable=false;
 assert(!fx::changeSetting(failure,true) && !failure.running && failure.off);
 fx::writable=true;
 failure.toggled=[](bool on){if(on)failure.failed=true;};
 send(R"({"type":"set","id":"test","value":true})");
 assert(fx::writes==2);
 assert(!fx::setLive(failure,true));
 assert(!failure.running && failure.off && failure.failed);
 fx::Module failedInstall={"optional","","",true,[](fx::Module&){throw 1;},nullptr,1};
 assert(!fx::setLive(failedInstall,true) && failedInstall.failed && failedInstall.off);
 fx::recordChecks(failedInstall,"A");
 assert(fx::writes==2 && !fx::previous.empty());
 fx::recordChecks(failedInstall,"B");
 assert(fx::writes==2);
 failedInstall.failed=false; failedInstall.noted=true;
 fx::recordChecks(failedInstall,"B");
 assert(fx::previous.empty());
 failedInstall.failed=true;
 fx::recordChecks(failedInstall,"B");
 fx::recordChecks(failedInstall,"B");
 assert(fx::writes==3 && fx::previous.empty());
 failedInstall.id="crash_test";
 fx::recordChecks(failedInstall,"B");
 fx::recordChecks(failedInstall,"B");
 assert(fx::writes==3 && fx::previous.empty());
 puts("PASS repeated failure, version change, successful reset, crash guard exclusion, worker exception, drain, shutdown, config rollback, normal, directory, delegated, independent, delayed state, invalid events and failed writes");
}
'''
with tempfile.TemporaryDirectory() as d:
 p=Path(d)/'state.cpp'
 p.write_text(code,encoding="utf-8")
 exe=p.with_suffix('.exe')
 subprocess.run([os.environ.get('MXBUI_GXX','g++'),'-std=c++20','-O2','-static','-I',str(src),str(p),'-o',str(exe)],check=True)
 subprocess.run([str(exe)],cwd=d,check=True)
