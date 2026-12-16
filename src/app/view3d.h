/*
 * 3D scene view: orbit camera, shaded geometry of every object, boundary / TF-SF / far-field
 * boxes, source and probe markers, the live field slice in place, the field as a volume
 * (src/app/volume.c, drawn after the geometry and stopped by its depth), and ray-cast
 * picking. Rendered offscreen (4x MSAA + depth) and composited into the viewport rectangle.
 */
#ifndef HEM_APP_VIEW3D_H
#define HEM_APP_VIEW3D_H

#include "app/prefs.h"
#include "app/slice.h"
#include "gpu/gpu_context.h"
#include "hem/scene.h"

#include <stdint.h>

struct HemVolume;

typedef struct HemView3D {
    HemGpu *gpu;
    WGPUTextureFormat target_format;
    WGPURenderPipeline mesh_solid, mesh_xray, lines, plane, blit;
    WGPUBuffer ubo, blit_ubo, vbuf;
    uint64_t vbuf_size;
    WGPUSampler sampler;
    WGPUTexture msaa, resolve, depth;
    WGPUTextureView msaa_view, resolve_view, depth_view;
    uint32_t tw, th;
    WGPUBindGroup bind_mesh[3], bind_plane, bind_blit; /* mesh: solid, x-ray, lines */
    WGPUTextureView plane_src; /* slice texture the plane bind group was made for */

    /* CPU geometry: [pos3 nrm3 col4] floats; triangles first, then lines */
    float *verts;
    uint32_t nverts, cap, ntri_verts, nline_verts;
    uint64_t hash; /* scene state the geometry was built from */

    /* camera (orbit about target) */
    double target[3];
    double yaw, pitch, dist; /* radians, metres */
    double fov;
    double extent; /* scene size used for markers and defaults */
    int framed;    /* camera fitted to the current domain */
    double framed_box[6];

    /* charged particles: small crosses drawn with the line pipeline, from their own buffer */
    float *pverts;
    uint32_t np_verts, p_cap;
    int p_dirty;
    WGPUBuffer pbuf;
    uint64_t pbuf_size;

    /* options */
    int xray;
    int show_slice;
    /* objects hidden in this view (View > Hide / Isolate): `hidden[i]` for object i < n_hidden,
     * owned by the app */
    const unsigned char *hidden;
    int n_hidden;

    /* the field as a volume: drawn when `volume` is set and volume_set.mode is not off */
    struct HemVolume *volume;
    HemVolumeSettings volume_set;
    int interacting;  /* camera moving or solver running: a lighter step budget */
    float inv_vp[16]; /* inverse view-projection of the last prepared frame */

    /* last frame (for picking) */
    double eye[3], fwd[3], right[3], up[3];
    float vx, vy, vw, vh; /* viewport rectangle in framebuffer pixels */
    float sx, sy, sw, sh; /* the safe area inside it, clear of the panels floating over it: the
                             camera frames and centres on it (sw <= 0: the whole viewport) */
    int ready;            /* offscreen image is valid for this frame */
} HemView3D;

/* A pick result in scene-tree terms (sel_kind 2 object, 3 source, 4 probe; 0 nothing). */
typedef struct HemPick {
    int kind;
    int index;
} HemPick;

int hem_view3d_init(HemView3D *v, HemGpu *gpu, WGPUTextureFormat target_format);
void hem_view3d_destroy(HemView3D *v);
/** Fit the camera to the scene domain (also called automatically for a new domain). */
void hem_view3d_reset_camera(HemView3D *v, const HemScene *scene);
/** Look along an axis (0..2) from the positive side. */
void hem_view3d_look_along(HemView3D *v, int axis);
void hem_view3d_orbit(HemView3D *v, double dx_px, double dy_px);
void hem_view3d_pan(HemView3D *v, double dx_px, double dy_px);
/** The safe area (framebuffer px) the camera frames and centres on, inside the viewport the
 *  view is drawn into: a lens shift, so the view fills the window under glass panels while
 *  Fit, the axis views and the first view use only the uncovered part. */
void hem_view3d_set_safe(HemView3D *v, float x, float y, float w, float h);
void hem_view3d_zoom(HemView3D *v, double steps);
/** Upload geometry and uniforms for this frame. `setup` may be NULL (no PML / slice). */
void hem_view3d_prepare(HemView3D *v, const HemScene *scene, const HemFdtdSetup *setup,
                        const HemSlice *slice, const HemSliceSettings *st, int sel_kind,
                        int sel_index, float x, float y, float w, float h, int fb_w, int fb_h);
/** Particles to draw (positions in m, colours 0xRRGGBB), as crosses `size` m across; n 0
 *  clears them. The view keeps its own copy. */
void hem_view3d_set_particles(HemView3D *v, const float *pos, const unsigned *rgb, long n,
                              double size);
/** Encode the offscreen pass (before the main pass). */
void hem_view3d_encode(HemView3D *v, WGPUCommandEncoder enc);
/** Draw the offscreen image inside the main pass (scissor set by the caller). */
void hem_view3d_blit(HemView3D *v, WGPURenderPassEncoder pass);
/** Object under a framebuffer position, using the last prepared camera. */
HemPick hem_view3d_pick(const HemView3D *v, const HemScene *scene, double px, double py);

#endif
