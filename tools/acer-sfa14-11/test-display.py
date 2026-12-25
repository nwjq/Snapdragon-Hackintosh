from pathlib import Path
import subprocess
import sys
import tempfile

default = Path(__file__).resolve().parents[2] / 'build/acer-sfa14-11/AcerDisplay.cpp'
cc = (Path(sys.argv[1]) if len(sys.argv) > 1 else default).read_text()
a=cc.index('static uint64_t losslessLinearRowBytes(')
b=cc.index('\n}',cc.index('static bool acerLosslessPlane(',a))+2
test=cc[a:b]+'''
bool accepted(uint64_t width, uint64_t height, uint32_t planes, uint64_t bpe, uint64_t bpr, uint64_t alloc, uint64_t off=0, uint64_t base=0) {
 const uint64_t pitch=losslessLinearRowBytes(bpr,width);
 if (!acerLosslessPlane(planes,bpe,bpr,pitch,base,off,alloc)) return false;
 return width && height && width<=pitch/4u && height<=(alloc-base-off)/pitch;
}
int main(){
 testVBL();
 assert(accepted(3600,2250,1,1024,14400*16,32400000));
 assert(!accepted(3600,2250,1,1024,14400*16,32399999));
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
# Test the actual timer and beam functions with the 2250-row HiDPI allocation.
a=cc.index('        fDpuVTotal = (vtotal >')
b=cc.index('        fDpuVsyncActive = true;',a)
c=cc.index('uint32_t XnuDisplay::dpuActiveRow(')
d=cc.index('void XnuDisplay::waitDpuSafeBeam(',c)
test = """struct XnuDisplay {
    bool fDpuPll = true;
    uint32_t fRefreshHz = 0;
    uint32_t fDpuHeight = 1600, fDpuVTotal = 0, fDpuVStart = 0;
    uint32_t fDpuPllTicks = 0, fDpuPllBadReads = 0;
    uint32_t fDpuIntfOff = 0, kIntfLineCount = 0, line = 0;
    uint32_t *fDpuMdp = &line;
    struct { unsigned v_height = 2250; } fVideo;
    uint32_t dpuActiveRow(uint32_t) const;
    bool dpuNextVBL(uint64_t, uint64_t, uint64_t *);
    void timing(uint32_t vtotal, uint32_t vstart) {
"""+cc[a:b]+"""
    }
};
"""+cc[c:d]+"""
void testVBL() {
    XnuDisplay d;
    for (unsigned hz = 60; hz <= 120; hz += 60) {
        const unsigned total = 198000 / hz;
        d.fRefreshHz = hz;
        d.timing(total, total - 1600);
        assert(d.fDpuVTotal == total && d.fDpuVStart == total - 1600);
        uint64_t due = 0;
        for (d.line = 0; d.line < total; ++d.line) {
            const unsigned row = d.line < total - 1600 ? 1600 : d.line - (total - 1600);
            assert(d.dpuActiveRow(d.line) == row);
            // Measure time in physical scan lines. Flips latch on line zero: the tick is past it, still inside blanking.
            assert(d.dpuNextVBL(d.line, total, &due));
            const unsigned next = d.line < 16 ? 16 : total + 16;
            assert(due == (next - d.line < total / 4 ? next + total : next));
            assert(due % total >= 8 && due % total < d.fDpuVStart);
            // A wake never inserts a second period at either refresh rate.
            assert(due < d.line + total + total / 4u);
        }
        assert(!d.dpuNextVBL(total, total, &due));
    }
}
""" + test
with tempfile.TemporaryDirectory() as t:
 p=Path(t)/'test.cpp'
 refresh = Path(__file__).resolve().parents[1]/'stage1-kc/native-display/X1EIdleRefresh.h'
 p.write_text(f'#include <cstdint>\n#include <cassert>\n#include "{refresh}"\n'+test)
 subprocess.run(['clang++','-std=c++17','-fsanitize=address,undefined',str(p),'-o',t+'/test'],check=True)
 subprocess.run([t+'/test'],check=True)
print('18 pitch and bounds checks plus 4950 scan lines passed')
