/*
 * virtio_gpu.h — virtio GPU, 2D: every output (scanout) of the card a monitor
 *
 * QEMU's virtio-vga and virtio-gpu-pci have up to 16 outputs on one card
 * (max_outputs=N).  The display driver (hal/display.c) makes each output
 * that has a monitor connected a head: a picture in guest memory that the
 * card copies to its output when told which part changed (VgpuFlush).
 * Monitors come and go at run time (QEMU: a UI window, or a VNC client's
 * SetDesktopSize, per output); VgpuChanged says when.
 */

#pragma once

#include "../include/types.h"

#define VGPU_MAX_DEVICES  2
#define VGPU_MAX_SCANOUTS 16

/* Find and start every virtio GPU (after PciInitialize); how many */
int  VgpuInit(void);
int  VgpuCount(void);
/* The card's name ("QEMU virtio-vga", "QEMU virtio-gpu"), its outputs, and
 * whether it is the VGA-compatible one whose framebuffer (BAR0) is @fb */
const char *VgpuName(int dev);
int  VgpuScanouts(int dev);
bool VgpuIsAt(int dev, UINT64 fb);
/* Let a Windows display driver have the virtio-vga at @fb (PciSetAside):
 * false if it is in use for 3D or for one of its outputs */
bool VgpuRelease(UINT64 fb);

/* The outputs with a monitor (bit N: output N), and each one's preferred
 * size (w[N] x h[N], what the monitor asks for) */
UINT32 VgpuConnected(int dev, int *w, int *h);
/* A monitor came or went since the last call (the card said so) */
bool VgpuChanged(int dev);

/* Show a @w x @h picture on output @scanout: *pixels (little-endian XRGB,
 * *stride pixels per line, physically contiguous) replaces the old one,
 * which is freed; @keep copies what fits of it across.  @w == 0 turns the
 * output off. */
bool VgpuShow(int dev, int scanout, int w, int h, bool keep, UINT32 **pixels, int *stride);
/* Copy a rectangle of the picture to the output */
void VgpuFlush(int dev, int scanout, int x, int y, int w, int h);

/* After S3 (QEMU resets the card): start it again and show every picture
 * it showed */
void VgpuResume(void);

/* 3D (a card with VIRGL, blobs, context capability sets and host-visible
 * memory, e.g. QEMU's virtio-vga-gl,venus=on,blob=on,hostmem=...): what a
 * Vulkan driver in a program (Mesa's Venus) and an OpenGL one (Mesa's
 * virgl) need, through um_gpu.c.
 * A context belongs to one program; its timelines are numbered from 1. */
typedef struct VgpuCtx VgpuCtx;
typedef struct VgpuBlob VgpuBlob;
bool      Vgpu3dPresent(void);
UINT64    Vgpu3dHostVisibleSize(void);
/* Capability set @id at @version into @out (at most @size bytes): its size, or -1 */
int       Vgpu3dCapset(UINT32 id, UINT32 version, void *out, UINT32 size);
VgpuCtx  *VgpuCtxCreate(UINT32 capset, const char *name);
void      VgpuCtxDestroy(VgpuCtx *c);
/* Queue a command stream for the host's ring @ring; when it has run there,
 * timeline @syncs[k] reaches @vals[k] (n == 0: no fence) */
bool      VgpuCtxSubmit(VgpuCtx *c, const void *cs, UINT32 size, UINT32 ring, int n,
                        const UINT32 *syncs, const UINT64 *vals);
/* A blob (after running the command stream @cs, which may create what it
 * refers to by @blob_id); one reference, the caller's */
VgpuBlob *VgpuBlobCreate(VgpuCtx *c, UINT32 blob_mem, UINT32 flags, UINT64 blob_id, UINT64 size,
                         const void *cs, UINT32 cs_size);
UINT32    VgpuBlobId(VgpuBlob *b);
/* Map it into the host-visible region: its physical address and size */
bool      VgpuBlobMap(VgpuBlob *b, UINT64 *pa, UINT64 *size);
void      VgpuBlobRef(VgpuBlob *b);
void      VgpuBlobUnref(VgpuBlob *b);
/* A virgl resource (RESOURCE_CREATE_3D: @p = target, format, bind, width,
 * height, depth, array_size, last_level, nr_samples, flags) whose guest
 * memory is the pages @frames (nframes == 0: none; on success it takes
 * them and frees them when it goes), attached to @c; one reference, the
 * caller's */
VgpuBlob *VgpuRes3dCreate(VgpuCtx *c, const UINT32 *p, PADDR *frames, UINT64 nframes);
/* A virgl resource's pages (false: a blob) */
bool      VgpuBlobFrames(VgpuBlob *b, const PADDR **frames, UINT64 *n);
/* Copy @box (x, y, z, w, h, d) of mip level @level between resource @b
 * and its guest memory at @offset (@to_host: into the resource); when
 * done, timeline @sync (0: none) reaches @value */
bool      VgpuTransfer3d(VgpuCtx *c, VgpuBlob *b, bool to_host, const UINT32 *box, UINT64 offset, UINT32 level,
                         UINT32 stride, UINT32 layer_stride, UINT32 sync, UINT64 value);
UINT32    VgpuSyncCreate(VgpuCtx *c, UINT64 value);
void      VgpuSyncDestroy(VgpuCtx *c, UINT32 id);
bool      VgpuSyncAccess(VgpuCtx *c, UINT32 id, int op, UINT64 *value);
void      VgpuDump(void);

/* Direct presentation: a virgl resource's frame written into the screen's
 * memory by the host (virtio_gpu.c).  Callers hold the desktop lock.  The
 * screen: @pages pages of @lines rows of @stride pixels (little-endian
 * XRGB) from physical address @phys, page @front on screen; the host
 * writes every page, or only page @only when that is not -1.  An overlay
 * holds the resource a window showed last. */
typedef struct { UINT64 allocation, binding; int device, output; } VgpuRamIdentity;
typedef struct {
    UINT64 phys;
    int stride, lines, pages, front, only;
    VgpuRamIdentity ram;                 /* allocation zero for non-RAM outputs */
} VgpuScreen;
/* One bounded upload per device. Stage under DesktopLock with both
 * writers already excluded. Poll outside DesktopLock to post and submit
 * the flush after the transfer's positive fence. Keep writers excluded
 * while pending. An unverified result requires device recovery. */
typedef struct { UINT64 epoch, serial; VgpuRamIdentity ram; } VgpuFlushTicket;
typedef enum {
    VGPU_FLUSH_BUSY,
    VGPU_FLUSH_STAGED,
    VGPU_FLUSH_DENIED,
} VgpuFlushBegin;
typedef enum {
    VGPU_FLUSH_PENDING,
    VGPU_FLUSH_VISIBLE,
    VGPU_FLUSH_RETIRED_ERROR,
    VGPU_FLUSH_UNVERIFIED,
    VGPU_FLUSH_INVALIDATED,
} VgpuFlushResult;
VgpuFlushBegin VgpuFlushTry(const VgpuScreen *s, int x, int y, int w, int h, VgpuFlushTicket *ticket);
VgpuFlushResult VgpuFlushPoll(const VgpuFlushTicket *ticket);
/* Capture under DesktopLock. Pins preserve the allocation across a binding
 * change. Consumers must still verify current output identity before use. */
bool VgpuRamScreen(int device, int output, VgpuScreen *screen);
bool VgpuRamPin(const VgpuScreen *screen);
void VgpuRamUnpin(VgpuRamIdentity identity);
/* Poll and enqueue 3D alias transitions without waiting for the device.
 * Reclaim after the synchronous 2D detach and outstanding 3D proof. */
void VgpuRamService(void);
void VgpuRamCollect(int device, int output);
typedef struct VgpuOverlay VgpuOverlay;
VgpuOverlay *VgpuOverlayCreate(void);
void         VgpuOverlayDestroy(VgpuOverlay *o);
/* What a present left to do: once the host reaches @seq (VgpuPresentWait),
 * touch (x, y, w, h) of the screen (VgpuScreenTouch: the host wrote that
 * memory behind the guest's back, and a write from the guest to each page
 * of it marks it changed for QEMU's display; under the desktop lock, which
 * keeps the desktop's own writes there out) */
typedef struct { UINT64 seq; int x, y, w, h; } VgpuShown;
bool         VgpuPresentWait(UINT64 seq);
void         VgpuScreenTouch(const VgpuScreen *s, int x, int y, int w, int h);

/* An opaque frontier for all scanout writes submitted on the direct
 * presentation device in one control queue epoch. */
typedef struct { UINT64 epoch, through; int device; } VgpuScanoutCheckpoint;
#ifdef NOVA_WM_SCENE_TEST
/* A software scene uses the live RAM allocation, binding and queue epoch.
 * A checked upload never transfers authority or maps RAM into the peer. */
typedef struct VgpuSceneOutput {
    VgpuScreen screen;
    UINT64 epoch;
    bool fenced;                         /* serialized VirGL software writer */
} VgpuSceneOutput;
bool VgpuSceneCapture(const VgpuScreen *screen, VgpuSceneOutput *output);
bool VgpuSceneUpload(const VgpuSceneOutput *output, int x, int y, int w, int h);
#endif
typedef enum {
    VGPU_SCANOUT_PENDING,
    VGPU_SCANOUT_RETIRED_OK,
    VGPU_SCANOUT_RETIRED_ERROR,     /* all writes retired, but a request or batch failed */
    VGPU_SCANOUT_UNVERIFIED,        /* completion identity was lost or was malformed */
    VGPU_SCANOUT_INVALIDATED,       /* the captured queue epoch is unavailable */
} VgpuScanoutRetirement;
/* Capture under DesktopLock after excluding new producers. Poll in a
 * worker without DesktopLock. Pending work is notified after g_lock is
 * released. Retirement does not certify the output identity or its pixels. */
bool VgpuScanoutCapture(VgpuScanoutCheckpoint *checkpoint);
#ifdef NOVA_WM_SCANOUT_DIAG
/* Snapshot this owned 2D queue without a 3D producer context. */
bool VgpuRamQueueCapture(const VgpuScreen *screen, VgpuScanoutCheckpoint *checkpoint);
/* Run the existing synchronous full upload and observe its exact ACKs. */
bool VgpuRamFlushBaseline(const VgpuScreen *screen);
#endif
VgpuScanoutRetirement VgpuScanoutPoll(const VgpuScanoutCheckpoint *checkpoint);
/* Observe a confirmed reset and acknowledged rebind of the same RAM
 * allocation. Hold DesktopLock and supply the exact pinned capture and
 * current display snapshot. Does not reset or wait on the device. */
bool VgpuRamResetRetired(const VgpuScreen *captured, const VgpuScanoutCheckpoint *frontier,
                         const VgpuScreen *current);
/* A frame in a blob's memory (Venus's linear images, which the host can
 * neither draw from nor read into the screen in Venus's context): virgl's
 * @format (B8G8R8A8, B8G8R8X8 or R8G8B8A8), rows of @stride bytes from @offset.  The
 * kernel's virgl context keeps a texture for the blob whose guest memory is
 * the blob's place in the host-visible region, and the host copies the
 * frame into it (a transfer to the host) before showing that */
typedef struct VgpuFrame { UINT32 format, stride; UINT64 offset; } VgpuFrame;
/* Narrow direct route for an already established producer context and a
 * host-only typed source. Try publishes the draw, without notifying the
 * device, under DesktopLock. Poll outside it to verify and queue readback. */
typedef struct { UINT64 epoch, serial; VgpuRamIdentity ram; } VgpuDirectTicket;
bool VgpuDirectReady(const VgpuScreen *screen);
#if defined(NOVA_WM_SCENE_TEST) && !defined(NOVA_WM_GL_SCANOUT_DIAG) && !defined(NOVA_WM_SCANOUT_DIAG)
#define NOVA_WM_GL_RUNTIME
#endif
#if defined(NOVA_WM_GL_RUNTIME) || defined(NOVA_WM_GL_SOFTWARE_FIRST)
#define NOVA_WM_GL_BOOTSTRAP
#endif
#if defined(NOVA_WM_GL_RUNTIME) || defined(NOVA_WM_GL_SCANOUT_DIAG)
#define NOVA_WM_GL_PROBE
#endif
#ifdef NOVA_WM_GL_PROBE
/* Synchronous positive-capability check for the captured device. */
bool VgpuGlPresenterCaps(int device);
#endif
#ifdef NOVA_WM_GL_BOOTSTRAP
/* Prepare the initial direct context off DesktopLock. The software-first
 * caller excludes legacy scanout submissions and physical reset meanwhile. */
bool VgpuGlPreparePresenter(const VgpuScreen *screen, UINT64 epoch);
#endif
bool VgpuDirectTry(VgpuBlob *src, int w, int h, const VgpuScreen *screen,
                   int x, int y, int dw, int dh, VgpuDirectTicket *ticket);
VgpuScanoutRetirement VgpuDirectPoll(const VgpuDirectTicket *ticket);
/* Copy the top left @w x @h of virgl resource @src (or of the frame @fr in
 * blob @src) into the pages of @s at (dx, dy) (clipped to it) as @dw x @dh
 * screen pixels: the same, twice (a monitor at scale 2 showing a frame of
 * logical pixels) or half (a monitor at scale 1 and a frame drawn for
 * scale 2) in each direction; @o holds @src (the blob's texture) from now
 * on.  The host may still be at it: @shown says what is left to do */
bool         VgpuOverlayPresent(VgpuOverlay *o, VgpuBlob *src, const VgpuFrame *fr, int w, int h, const VgpuScreen *s,
                                int dx, int dy, int dw, int dh, VgpuShown *shown);
/* Write (x, y, w, h) of @o, screen pixels from its top left, at (dx, dy)
 * of @s again (the desktop drew there) */
bool         VgpuOverlayShow(VgpuOverlay *o, const VgpuScreen *s, int x, int y, int dx, int dy, int w, int h);
int       VgpuWait(VgpuCtx *c, int n, const UINT32 *ids, const UINT64 *vals, bool any, UINT64 timeout_ns);
