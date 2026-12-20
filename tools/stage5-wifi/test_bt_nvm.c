// SPDX-License-Identifier: BSD-2-Clause-Patent
// Synthetic tag records only. Build with -I../stage1-kc/native-bt.
#include "X1EQcaBt.c"
#include <assert.h>

int main(void)
{
    for (unsigned i = 0; i < 16; ++i) {
        const bool ibs = i & 1, software = i & 2, deep = i & 4;
        const size_t offset = (i & 8) ? 0 : 4; // with or without the outer TLV
        uint8_t data[36] = {
            4, 32, 0, 0, 2, 28, 0, 0,
            17, 0, 3, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0x21, 0x10, 4,
            27, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0x0e
        };
        if (software) data[20] |= 0x80;
        if (deep) data[35] |= 1;
        const size_t size = sizeof(data) - offset;
        for (size_t len = 0; len < size; ++len)
            assert(patch_nvm_tags(data + offset, len, 0x12, ibs) < 0);
        assert(!patch_nvm_tags(data + offset, size, 0x12, ibs));
        assert(data[20] == (ibs ? 0xa1 : 0x21));
        assert(data[21] == 0x12 && data[22] == 4);
        assert(data[35] == (ibs && deep ? 0x0f : 0x0e));
    }
}
