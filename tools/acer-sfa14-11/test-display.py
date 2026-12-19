from pathlib import Path
import tempfile,subprocess
cc=(Path(__file__).resolve().parents[2] / 'build/acer-sfa14-11/AcerDisplay.cpp').read_text()
a=cc.index('static uint64_t losslessLinearRowBytes(')
b=cc.index('\n}',a)+2
c=cc.index('        const bool linearMetal =')
d=cc.index('        base+=off;',c)
test=cc[a:b]+'''
bool accepted(uint64_t width, uint64_t height, uint32_t planes, uint64_t bpe, uint64_t bpr, uint64_t alloc, uint64_t off=0, uint64_t base=0) {
 const uint64_t pitch=losslessLinearRowBytes(bpr,width);
 auto failFrame=[](const char *){return false;};
'''+cc[c:d]+'''
 return width && height && width<=pitch/4u && height<=(alloc-base-off)/pitch;
}
int main(){
 constexpr uint64_t w=1360,h=779,row=w*4,n=h*row;
 assert(accepted(w,h,1,4,row,n));
 assert(accepted(1360,779,1,1024,87040,4333568));
 assert(!accepted(1360,779,1,1024,87040,n-1));
 assert(!accepted(1360,779,1,1024,5440,4333568));
 assert(!accepted(1360,779,1,1024,87040,4333568,4333568));
 assert(!accepted(1360,779,2,1024,87040,4333568));
 assert(accepted(w,h,1,1,row*16,n));
 assert(!accepted(w,h,1,1,row*16,n-1));
 assert(!accepted(w,h,1,1,row*16,n,1));
 assert(!accepted(w,h,1,1,row*16,n,UINT64_MAX));
 assert(!accepted(w,h,1,1,1408,1097728));
 assert(!accepted(w,h,0,1,row*16,n));
 assert(!accepted(w,h,2,1,row*16,n));
 assert(!accepted(w,h,1,1,row*16+1,n));
 assert(!accepted(w,h,1,2,row*16,n));
 assert(!accepted(w,h,1,1,0,n));
}
'''
with tempfile.TemporaryDirectory() as t:
 p=Path(t)/'test.cpp'
 p.write_text('#include <cstdint>\n#include <cassert>\n'+test)
 subprocess.run(['clang++','-std=c++17','-fsanitize=address,undefined',str(p),'-o',t+'/test'],check=True)
 subprocess.run([t+'/test'],check=True)
print('16 pitch and bounds checks passed')
