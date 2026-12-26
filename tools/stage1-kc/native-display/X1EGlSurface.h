// SPDX-License-Identifier: MIT
// Kernel half of OpenGL windows. Apple's OpenGL renderer on Metal opens the accelerator once per window surface
// (IOAccelCreateSurface) and fetches the two IOSurfaces behind the window with IOAccelSurfaceControl. The Metal
// driver allocates those (NMV2GLDrawable in the stage 4 frontend) and registers them here. Without this half a window
// has no default framebuffer: drawing fails with GL_INVALID_FRAMEBUFFER_OPERATION and the window stays blank.
//
// Adapted from UniXNU/Adreno740 NativeAdrenoPublish.cpp, commit cecd849d "Add IOAccelSurface and IOSurfaceSendRight GL
// drawable broker for AppleMetalOpenGLRenderer". Copyright (c) 2026 NativeAdreno contributors
//
// Permission is hereby granted, free of charge, to any person obtaining a copy of this software and associated
// documentation files (the "Software"), to deal in the Software without restriction, including without limitation the
// rights to use, copy, modify, merge, publish, distribute, sublicense, and/or sell copies of the Software, and to permit
// persons to whom the Software is furnished to do so, subject to the following conditions:
//
// The above copyright notice and this permission notice shall be included in all copies or substantial portions of the
// Software.
//
// THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE
// WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR
// COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR
// OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.
#pragma once
#include <IOKit/IOReturn.h>
#include <stdint.h>

namespace x1e_gl {

// IOAccelSurface selectors (IOKitUser IOAccelSurfaceControl.c) and the Metal driver's own three.
enum : uint32_t {
	kGetState = 2, kSetShapeBacking = 6, kSetIdMode = 7, kSetScale = 8, kSetShape = 9, kFlush = 10, kControl = 16,
	kSetShapeBackingAndLength = 17, kQuery = 20, kRegister = 21, kUnregister = 22,
	kControlGetIOSurfacePort = 0x14, // IOAccelSurfaceControl: send right to buffer 0 or 1
	kStateIdle = 1,
};

struct Surface {
	Surface *next;
	uint64_t owner;       // unique process id: unlike a task pointer it is never used again
	const void *broker;   // the connection that registered the buffers
	void *buffers[2];     // IOSurfaceSendRight objects, one reference each
	uint64_t mode, token;
	uint32_t sid, width, height, flags, users; // users: connections bound to this surface
};

// Provided by the includer.
Surface *make();                  // zeroed, or nullptr
void discard(Surface *s);
void retain(void *buffer);
void release(void *buffer);

// The surfaces of all processes. The caller holds one lock around every call; dropping a buffer never comes back here.
class Table {
public:
	static constexpr unsigned kPerOwner = 256;

	// A connection takes sid as its surface and gives up the one it had (bound).
	IOReturn bind(uint64_t owner, uint32_t &bound, uint32_t sid, uint32_t flags)
	{
		if (!sid) return kIOReturnBadArgument;
		Surface *s = find(owner, sid, bound != sid); // before the old one goes: a full table then changes nothing
		if (!s) return bound == sid ? kIOReturnNotFound : kIOReturnNoResources;
		s->flags = flags;
		if (bound == sid) return kIOReturnSuccess;
		++s->users;
		unbind(owner, bound);
		bound = sid;
		return kIOReturnSuccess;
	}

	IOReturn shape(uint64_t owner, uint32_t bound, int width, int height)
	{
		if (!bound) return kIOReturnNotReady;
		Surface *s = find(owner, bound, false);
		if (s && width > 0 && height > 0) {
			s->width = static_cast<uint32_t>(width);
			s->height = static_cast<uint32_t>(height);
		}
		return kIOReturnSuccess;
	}

	// out: known, width, height, mode
	void query(uint64_t owner, uint32_t sid, uint64_t *out)
	{
		const Surface *s = sid ? find(owner, sid, false) : nullptr;
		out[0] = s ? 1 : 0;
		out[1] = s ? s->width : 0;
		out[2] = s ? s->height : 0;
		out[3] = s ? (s->mode ? s->mode : s->flags) : 0;
	}

	// Takes over the caller's references to both buffers on success.
	IOReturn attach(uint64_t owner, const void *broker, uint32_t sid, void *const *buffers, uint64_t mode, uint64_t &token)
	{
		if (!sid || !buffers[0] || !buffers[1]) return kIOReturnBadArgument;
		Surface *s = find(owner, sid, true);
		if (!s) return kIOReturnNoResources;
		for (int i = 0; i < 2; ++i) {
			if (s->buffers[i]) release(s->buffers[i]);
			s->buffers[i] = buffers[i];
		}
		s->broker = broker;
		s->mode = mode;
		token = s->token = ++fTokens;
		return kIOReturnSuccess;
	}

	// token: from attach. An older one leaves the newer buffers alone.
	void detach(uint64_t owner, uint32_t sid, uint64_t token)
	{
		Surface *s = find(owner, sid, false);
		if (s && s->token && s->token == token) forget(s);
	}

	// One more reference for the caller, or nullptr.
	void *buffer(uint64_t owner, uint32_t bound, uint64_t index)
	{
		Surface *s = bound && index < 2 ? find(owner, bound, false) : nullptr;
		if (!s || !s->buffers[index]) return nullptr;
		retain(s->buffers[index]);
		return s->buffers[index];
	}

	// The connection goes, and with it the surface it was bound to and all buffers it registered.
	void close(uint64_t owner, const void *broker, uint32_t &bound)
	{
		unbind(owner, bound);
		bound = 0;
		for (Surface *s = fFirst, *next; s; s = next) {
			next = s->next;
			if (s->owner == owner && s->broker == broker) forget(s);
		}
	}

	bool empty() const { return !fFirst; }

private:
	Surface *find(uint64_t owner, uint32_t sid, bool create)
	{
		unsigned mine = 0;
		for (Surface *s = fFirst; s; s = s->next) {
			if (s->owner != owner) continue;
			if (s->sid == sid) return s;
			++mine;
		}
		Surface *s = create && mine < kPerOwner ? make() : nullptr;
		if (s) {
			s->owner = owner;
			s->sid = sid;
			s->next = fFirst;
			fFirst = s;
		}
		return s;
	}

	void unbind(uint64_t owner, uint32_t bound)
	{
		Surface *s = bound ? find(owner, bound, false) : nullptr;
		if (s && s->users) {
			--s->users;
			reap(s);
		}
	}

	void forget(Surface *s)
	{
		for (void *&b : s->buffers) {
			if (b) release(b);
			b = nullptr;
		}
		s->broker = nullptr;
		s->mode = s->token = 0;
		reap(s);
	}

	void reap(Surface *s)
	{
		if (s->users || s->token) return;
		Surface **p = &fFirst;
		while (*p != s) p = &(*p)->next;
		*p = s->next;
		discard(s);
	}

	Surface *fFirst = nullptr;
	uint64_t fTokens = 0;
};

} // namespace x1e_gl
