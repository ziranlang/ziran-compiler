/* Read length-prefixed WebP files from standard input and report everything the
 * API shows: features, pixels, frames, chunks and rewritten files. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <webp/decode.h>
#include <webp/demux.h>
#include <webp/mux.h>

enum { PIXELS = 1 << 22 };

static uint32_t hash(const uint8_t *p, size_t n) {
  uint32_t h = 2166136261u;
  for (size_t k = 0; k < n; k++) {
    h = (h ^ p[k]) * 16777619u;
  }
  return h;
}

static void decode(const uint8_t *p, size_t n, int width, int height, int kind) {
  static uint8_t *(*const into[5])(const uint8_t *, size_t, uint8_t *, size_t, int) = {
      WebPDecodeRGBAInto, WebPDecodeBGRInto, WebPDecodeARGBInto, WebPDecodeRGBInto,
      WebPDecodeBGRAInto};
  if (width <= 0 || height <= 0 || (uint64_t)width * height > PIXELS) {
    printf(" too large");
    return;
  }
  /* Padded rows must keep what is between the images. */
  int stride = width * (kind & 1 ? 3 : 4) + kind;
  size_t size = (size_t)stride * height;
  uint8_t *out = malloc(size);
  memset(out, 0x5a, size);
  if (into[kind](p, n, out, size, stride)) {
    printf(" pixels %08x", (unsigned)hash(out, size));
  } else {
    printf(" rejected");
  }
  if (into[kind](p, n, out, size - kind - 1, stride)) {
    printf(" fits a small buffer");
  }
  free(out);
}

static void features(const uint8_t *p, size_t n, int kind) {
  WebPBitstreamFeatures f;
  int width = -1, height = -1;
  VP8StatusCode status = WebPGetFeatures(p, n, &f);
  int info = WebPGetInfo(p, n, &width, &height);
  printf("features %d", status);
  if (status == VP8_STATUS_OK) {
    printf(" %dx%d alpha %d animation %d format %d", f.width, f.height, f.has_alpha,
           f.has_animation, f.format);
  }
  printf(" info %d %dx%d", info, width, height);
  if (info) {
    decode(p, n, width, height, kind);
  }
  printf("\n");
}

static void chunks(WebPDemuxer *demux) {
  static const char tags[4][5] = {"ICCP", "EXIF", "XMP ", "teST"};
  for (int k = 0; k < 4; k++) {
    WebPChunkIterator it;
    for (int more = WebPDemuxGetChunk(demux, tags[k], 1, &it); more;
         more = WebPDemuxNextChunk(&it)) {
      printf("%s %d/%d %u %08x\n", tags[k], it.chunk_num, it.num_chunks,
             (unsigned)it.chunk.size, (unsigned)hash(it.chunk.bytes, it.chunk.size));
    }
    WebPDemuxReleaseChunkIterator(&it);
    if (WebPDemuxGetChunk(demux, tags[k], 0, &it)) {
      printf("last %d", it.chunk_num);
      printf(" %d\n", WebPDemuxPrevChunk(&it));
    }
    WebPDemuxReleaseChunkIterator(&it);
  }
}

static void demux(WebPData data, int partial) {
  WebPDemuxState state = WEBP_DEMUX_PARSE_ERROR;
  WebPDemuxer *d = partial ? WebPDemuxPartial(&data, &state) : WebPDemux(&data);
  printf("%s %d state %d", partial ? "partial" : "demux", d != 0, state);
  for (int k = WEBP_FF_FORMAT_FLAGS; d && k <= WEBP_FF_FRAME_COUNT; k++) {
    printf(" %u", (unsigned)WebPDemuxGetI(d, (WebPFormatFeature)k));
  }
  printf("\n");
  if (!d) {
    return;
  }
  WebPIterator it;
  for (int more = WebPDemuxGetFrame(d, 1, &it); more; more = WebPDemuxNextFrame(&it)) {
    printf("frame %d/%d %d,%d %dx%d %d ms %d %d complete %d alpha %d at %u %u",
           it.frame_num, it.num_frames, it.x_offset, it.y_offset, it.width, it.height,
           it.duration, it.dispose_method, it.blend_method, it.complete, it.has_alpha,
           (unsigned)(it.fragment.size ? it.fragment.bytes - data.bytes : 0),
           (unsigned)it.fragment.size);
    if (!partial) {
      decode(it.fragment.bytes, it.fragment.size, it.width, it.height, 0);
    }
    printf("\n");
  }
  if (WebPDemuxGetFrame(d, 0, &it)) {
    printf("last %d", it.frame_num);
    printf(" %d", WebPDemuxPrevFrame(&it));
    printf(" %d\n", it.frame_num);
  }
  WebPDemuxReleaseIterator(&it);
  chunks(d);
  WebPDemuxDelete(d);
}

static void assemble(WebPMux *m, const char *what, WebPData file) {
  WebPDemuxer *d = WebPDemux(&file);
  int frames = 0;
  WebPDemuxDelete(d);
  WebPMuxNumChunks(m, WEBP_CHUNK_ANMF, &frames);
  if (!d && frames) { /* libwebp aborts when frames are too far out. */
    return;
  }
  WebPData out = {0};
  int error = WebPMuxAssemble(m, &out);
  printf("%s %d %u %08x\n", what, error, (unsigned)out.size,
         (unsigned)hash(out.bytes, out.size));
  WebPDataClear(&out);
}

static void mux(WebPData data, int copy) {
  WebPMux *m = WebPMuxCreate(&data, copy);
  printf("mux %d", m != 0);
  if (m) {
    static const char tags[4][5] = {"ICCP", "EXIF", "XMP ", "teST"};
    int width, height, count;
    uint32_t flags = 0;
    int size = WebPMuxGetCanvasSize(m, &width, &height);
    printf(" %d %dx%d", size, width, height);
    printf(" %d", WebPMuxGetFeatures(m, &flags));
    printf(" flags %u", (unsigned)flags);
    for (int k = WEBP_CHUNK_VP8X; k <= WEBP_CHUNK_NIL; k++) {
      if (k != WEBP_CHUNK_DEPRECATED) {
        printf(" %d",
               WebPMuxNumChunks(m, (WebPChunkId)k, &count) == WEBP_MUX_OK ? count : -1);
      }
    }
    printf("\n");
    for (int k = 0; k < 4; k++) {
      WebPData chunk = {0};
      int error = WebPMuxGetChunk(m, tags[k], &chunk);
      printf("%s %d %u %08x\n", tags[k], error, (unsigned)chunk.size,
             (unsigned)hash(chunk.bytes, chunk.size));
    }
    assemble(m, "again", data);
    WebPData profile = {(const uint8_t *)"profile", 7},
             exif = {(const uint8_t *)"exif", 4};
    printf("set %d", WebPMuxSetChunk(m, "ICCP", &profile, copy));
    printf(" %d", WebPMuxSetChunk(m, "EXIF", &exif, copy));
    printf(" delete %d", WebPMuxDeleteChunk(m, "XMP "));
    printf(" %d", WebPMuxDeleteChunk(m, "teST"));
    printf(" image %d\n", WebPMuxDeleteChunk(m, "ALPH"));
    assemble(m, "edited", data);
  }
  WebPMuxDelete(m);
  m = WebPMuxNew();
  WebPData unknown = {(const uint8_t *)"later", 5};
  int error = WebPMuxSetImage(m, &data, copy);
  printf("%s %d\n", "set image", error);
  if (error == WEBP_MUX_OK) {
    assemble(m, "plain", data);
    printf("test %d\n", WebPMuxSetChunk(m, "teST", &unknown, copy));
    assemble(m, "with test", data);
  }
  WebPMuxDelete(m);
}

int main(void) {
  uint8_t head[4];
  for (int k = 0; fread(head, 1, 4, stdin) == 4; k++) {
    size_t size =
        (size_t)head[0] << 24 | (size_t)head[1] << 16 | (size_t)head[2] << 8 | head[3];
    uint8_t *bytes = malloc(size ? size : 1);
    if (!bytes || fread(bytes, 1, size, stdin) != size) {
      return 1;
    }
    WebPData data = {bytes, size};
    features(bytes, size, k % 5);
    demux(data, 0);
    demux(data, 1);
    mux(data, k & 1);
    printf("--\n");
    free(bytes);
  }
  return 0;
}
