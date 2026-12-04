from pathlib import Path
import subprocess, tempfile
s=(Path(__file__).resolve().parents[1] / 'robotarm.ino').read_text()
callbacks=s[s.index('bool zbManual()'):s.index('void onZbWlan')]
preamble='''#include <cassert>
#include <cmath>
#include <algorithm>
using std::lroundf;
template<class T>T constrain(T x,T a,T b){return std::min(b,std::max(a,x));}
bool g_auto=false,g_webHold=false,g_servoOn=false; unsigned g_zbCmdAt=0,g_lastMove=0,g_nextEpAt=0,g_lastMs=0;
int g_base=0,g_j1=0,g_j2=0,g_grip=90; const int GRIP_MIN=80;
struct Prefs {bool saved=false;int writes=0;void putBool(const char*,bool b){saved=b;writes++;}void putInt(const char*,int){writes++;}}prefs;
unsigned millis(){return 100;}
void applyAll(){}
void stopMotors(){g_auto=false;g_base=g_j1=g_j2=0;}
'''
test='''int main(){
onZbAuto(1); assert(g_auto && prefs.saved); int writes=prefs.writes;
for(float v: {-100.f,0.f,80.f,180.f}) {onZbBase(v);onZbJ1(v);onZbJ2(v);onZbGrip(v);}
assert(g_auto && prefs.saved && prefs.writes==writes);
assert(g_base==0 && g_j1==0 && g_j2==0 && g_grip==90);
onZbAuto(0);assert(!g_auto && !prefs.saved);
onZbBase(80);onZbJ1(-70);onZbJ2(60);onZbGrip(20);
assert(g_base==80 && g_j1==-70 && g_j2==60 && g_grip==80);
onZbAuto(1);onZbBase(0);assert(g_auto && prefs.saved && g_base==80);
}
'''
with tempfile.TemporaryDirectory(prefix='robotarm-auto-test-') as tmp:
 cpp=Path(tmp)/'test.cpp'
 binary=Path(tmp)/'test'
 cpp.write_text(preamble+callbacks+test)
 subprocess.run(['g++','-std=c++17',str(cpp),'-o',str(binary)],check=True)
 subprocess.run([str(binary)],check=True)
 print('Zigbee callback behavior tests passed')
# WLAN existing handler gates all manual fields after processing auto.
a=s[s.index('void handleApi()'):s.index('void handleState()')]
assert a.index('if (server.hasArg("auto"))') < a.index('if (!g_auto)')
for key in ['base','j1','j2','grip']:
 assert a.index('if (!g_auto)') < a.index('if (server.hasArg("'+key+'"))')
print('WLAN guard structural checks passed')
