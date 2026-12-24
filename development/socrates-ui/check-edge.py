import pathlib,subprocess,tempfile,sys
src=(pathlib.Path(sys.argv[1])/'NativeHidInput.cpp').read_text()
code=src[src.index('static const int32_t kEdgeX'):src.index('\n}',src.index('static constexpr bool startsAtEdge'))+2]
with tempfile.TemporaryDirectory() as d:
 p=pathlib.Path(d)/'edges'
 subprocess.run(['xcrun','clang++','-std=c++17','-x','c++','-','-o',p],input='#include <stdint.h>\n#include <cassert>\n'+code+'''
int main(){
  for (int row=0;row<3200;row++) for(int col=0;col<1440;col++){
    int x=col*65536/1440,y=row*65536/3200;
    bool orig=x<kEdgeX||x>65536-kEdgeX||y<kEdgeY||y>65536-kEdgeY;
    bool after=startsAtEdge(x,y);
    assert(after==(orig||(col<864 && row<108)));
  }
}
''',text=True,check=True)
 subprocess.run([p],check=True)
 print('PASS 1440x3200 top-edge classifier')
