// SPDX-License-Identifier: MIT
#include "X1EGlSurface.h"
#include <cassert>
#include <cstdio>
#include <cstdlib>
static int nodes, spare = -1; // spare: allocations left, or -1
struct Buffer { int refs = 1; };
namespace x1e_gl {
Surface *make()
{
	if (!spare) return nullptr;
	if (spare > 0) --spare;
	++nodes;
	return static_cast<Surface *>(calloc(1, sizeof(Surface)));
}
void discard(Surface *s) { --nodes; free(s); }
void retain(void *b) { ++static_cast<Buffer *>(b)->refs; }
void release(void *b) { assert(static_cast<Buffer *>(b)->refs-- > 0); }
}
using namespace x1e_gl;
int main()
{
	Table t;
	const uint64_t me = 100, other = 200;
	uint32_t window = 0, more = 0, theirs = 0;
	int broker = 0, broker2 = 0;
	uint64_t q[4], tok = 0, tok2 = 0;

	// A window: bind, size, register, fetch both buffers.
	assert(t.shape(me, window, 10, 10) == kIOReturnNotReady);
	assert(t.bind(me, window, 0, 0) == kIOReturnBadArgument && !window);
	assert(!t.bind(me, window, 7, 0x30) && window == 7);
	assert(!t.shape(me, window, 640, 480) && !t.shape(me, window, 0, -1));
	t.query(me, 7, q);
	assert(q[0] == 1 && q[1] == 640 && q[2] == 480 && q[3] == 0x30);
	t.query(other, 7, q);
	assert(!q[0] && !q[1] && !q[2] && !q[3]); // another process has its own numbers
	Buffer b[8];
	void *first[] = {&b[0], &b[1]}, *second[] = {&b[2], &b[3]}, *half[] = {&b[4], nullptr};
	assert(!t.buffer(me, window, 0));
	assert(t.attach(me, &broker, 7, half, 0, tok) == kIOReturnBadArgument && b[4].refs == 1);
	assert(!t.attach(me, &broker, 7, first, 0x99, tok) && tok);
	assert(t.buffer(me, window, 0) == &b[0] && t.buffer(me, window, 1) == &b[1] && b[0].refs == 2 && b[1].refs == 2);
	assert(!t.buffer(me, window, 2) && !t.buffer(me, 0, 0) && !t.buffer(other, 7, 0));
	t.query(me, 7, q);
	assert(q[3] == 0x99);

	// A resize registers new ones; the old token no longer does anything.
	assert(!t.attach(me, &broker, 7, second, 0, tok2) && tok2 != tok && b[0].refs == 1 && b[1].refs == 1);
	t.detach(me, 7, tok);
	assert(t.buffer(me, window, 0) == &b[2]);
	t.detach(other, 7, tok2);
	assert(b[3].refs == 1);
	t.detach(me, 7, tok2);
	assert(!t.buffer(me, window, 0) && b[2].refs == 1 && b[3].refs == 0 && nodes == 1); // still bound

	// Two connections on one surface; it goes with the last.
	assert(!t.bind(me, more, 7, 1) && !t.bind(me, more, 7, 2));
	t.close(me, &more, window);
	assert(!window && nodes == 1);
	t.query(me, 7, q);
	assert(q[0] == 1 && q[3] == 2);
	assert(!t.bind(me, more, 8, 0) && more == 8 && nodes == 1);
	t.query(me, 7, q);
	assert(!q[0]);

	// Buffers registered before any window is bound, by two connections; each takes only its own along.
	Buffer c[4];
	void *x[] = {&c[0], &c[1]}, *y[] = {&c[2], &c[3]};
	assert(!t.attach(me, &broker, 9, x, 0, tok) && !t.attach(me, &broker2, 10, y, 0, tok2) && nodes == 3);
	assert(!t.bind(other, theirs, 9, 0) && nodes == 4);
	t.close(me, &broker, window);
	assert(c[0].refs == 0 && c[1].refs == 0 && c[2].refs == 1 && nodes == 3);
	t.close(me, &broker2, more);
	assert(c[2].refs == 0 && c[3].refs == 0 && nodes == 1 && !more);
	t.close(me, &broker2, more);
	t.close(other, &broker, theirs);
	assert(t.empty() && !nodes);

	// A full table or no memory: the connection keeps the surface it has.
	uint32_t s[Table::kPerOwner + 1] = {};
	for (unsigned i = 0; i < Table::kPerOwner; ++i) assert(!t.bind(me, s[i], i + 1, 0));
	assert(t.bind(me, s[Table::kPerOwner], 5000, 0) == kIOReturnNoResources && !s[Table::kPerOwner]);
	assert(t.bind(me, s[0], 5000, 0) == kIOReturnNoResources && s[0] == 1);
	assert(!t.bind(other, theirs, 1, 0)); // another process is not affected
	for (uint32_t &v : s) t.close(me, &v, v);
	spare = 0;
	assert(t.bind(other, theirs, 2, 0) == kIOReturnNoResources && theirs == 1);
	Buffer d[2];
	void *z[] = {&d[0], &d[1]};
	assert(t.attach(other, &broker, 3, z, 0, tok) == kIOReturnNoResources && d[0].refs == 1); // the caller keeps its references
	t.close(other, &theirs, theirs);
	assert(t.empty() && !nodes);
	puts("ok");
}
