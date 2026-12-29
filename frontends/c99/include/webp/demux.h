/* WebP frames and metadata. WebPAnimDecoder is not declared. */
#ifndef WEBP_WEBP_DEMUX_H_
#define WEBP_WEBP_DEMUX_H_
#include "../../../../../../modules/raster/webp_demux.h"
#include "decode.h"
#include "mux_types.h"

#define WEBP_DEMUX_ABI_VERSION 0x0107

typedef ZrwDemux WebPDemuxer;

typedef enum WebPDemuxState {
  WEBP_DEMUX_PARSE_ERROR = -1,
  WEBP_DEMUX_PARSING_HEADER = 0,
  WEBP_DEMUX_PARSED_HEADER = 1,
  WEBP_DEMUX_DONE = 2
} WebPDemuxState;

typedef enum WebPFormatFeature {
  WEBP_FF_FORMAT_FLAGS,
  WEBP_FF_CANVAS_WIDTH,
  WEBP_FF_CANVAS_HEIGHT,
  WEBP_FF_LOOP_COUNT,
  WEBP_FF_BACKGROUND_COLOR,
  WEBP_FF_FRAME_COUNT
} WebPFormatFeature;

typedef struct WebPIterator {
  int frame_num, num_frames, x_offset, y_offset, width, height, duration;
  WebPMuxAnimDispose dispose_method;
  int complete;
  WebPData fragment;
  int has_alpha;
  WebPMuxAnimBlend blend_method;
  uint32_t pad[2];
  void *private_;
} WebPIterator;

typedef struct WebPChunkIterator {
  int chunk_num, num_chunks;
  WebPData chunk;
  uint32_t pad[6];
  void *private_;
} WebPChunkIterator;

WEBP_EXTERN int WebPGetDemuxVersion(void) {
  return 1 << 16 | 5 << 8;
}

WEBP_EXTERN WebPDemuxer *WebPDemux(const WebPData *data) {
  ZrwDemuxState state;
  return data ? zrw_open_demux(*data, 0, &state) : 0;
}

WEBP_EXTERN WebPDemuxer *WebPDemuxPartial(const WebPData *data, WebPDemuxState *state) {
  ZrwDemuxState found = ZRW_DEMUX_ERROR;
  WebPDemuxer *dmux = data ? zrw_open_demux(*data, 1, &found) : 0;
  if (state) {
    *state = (WebPDemuxState)found;
  }
  return dmux;
}

WEBP_EXTERN void WebPDemuxDelete(WebPDemuxer *dmux) {
  if (dmux) {
    zrw_close_demux(dmux);
  }
}

WEBP_EXTERN uint32_t WebPDemuxGetI(const WebPDemuxer *dmux, WebPFormatFeature feature) {
  if (!dmux) {
    return 0;
  }
  switch (feature) {
  case WEBP_FF_FORMAT_FLAGS:
    return dmux->flags;
  case WEBP_FF_CANVAS_WIDTH:
    return dmux->width;
  case WEBP_FF_CANVAS_HEIGHT:
    return dmux->height;
  case WEBP_FF_LOOP_COUNT:
    return dmux->loops;
  case WEBP_FF_BACKGROUND_COLOR:
    return dmux->background;
  case WEBP_FF_FRAME_COUNT:
    return dmux->frames;
  }
  return 0;
}

static int ziran_webp_frame(WebPIterator *iter, int number) {
  const WebPDemuxer *d = iter->private_;
  if (!d || number < 0 || number > d->frames) {
    return 0;
  }
  const ZrwFrame *f = d->first;
  if (!number) {
    number = d->frames;
  }
  while (f && f->number != number) {
    f = f->next;
  }
  if (!f) {
    return 0;
  }
  iter->frame_num = f->number;
  iter->num_frames = d->frames;
  iter->x_offset = f->x;
  iter->y_offset = f->y;
  iter->width = f->width;
  iter->height = f->height;
  iter->has_alpha = f->has_alpha;
  iter->duration = f->duration;
  iter->dispose_method =
      f->background ? WEBP_MUX_DISPOSE_BACKGROUND : WEBP_MUX_DISPOSE_NONE;
  iter->blend_method = f->no_blend ? WEBP_MUX_NO_BLEND : WEBP_MUX_BLEND;
  iter->complete = f->complete;
  iter->fragment = zrw_frame_data(d, f);
  return 1;
}

WEBP_EXTERN int WebPDemuxGetFrame(const WebPDemuxer *dmux, int frame_number,
                                  WebPIterator *iter) {
  if (!iter) {
    return 0;
  }
  *iter = (WebPIterator){.private_ = (void *)dmux};
  return ziran_webp_frame(iter, frame_number);
}

WEBP_EXTERN int WebPDemuxNextFrame(WebPIterator *iter) {
  return iter && ziran_webp_frame(iter, iter->frame_num + 1);
}

WEBP_EXTERN int WebPDemuxPrevFrame(WebPIterator *iter) {
  return iter && iter->frame_num > 1 && ziran_webp_frame(iter, iter->frame_num - 1);
}

WEBP_EXTERN void WebPDemuxReleaseIterator(WebPIterator *iter) {
  (void)iter;
}

static int ziran_webp_chunk(WebPChunkIterator *iter, const void *tag, int number) {
  const WebPDemuxer *d = iter->private_;
  int count;
  if (!d || !tag || number < 0) {
    return 0;
  }
  const ZrwChunk *c = zrw_find_chunk(d, tag, number, &count);
  if (!c) {
    return 0;
  }
  iter->chunk = (WebPData){d->bytes + c->span.at + 8, c->span.size - 8};
  iter->num_chunks = count;
  iter->chunk_num = number ? number : count;
  return 1;
}

WEBP_EXTERN int WebPDemuxGetChunk(const WebPDemuxer *dmux, const char fourcc[4],
                                  int chunk_number, WebPChunkIterator *iter) {
  if (!iter) {
    return 0;
  }
  *iter = (WebPChunkIterator){.private_ = (void *)dmux};
  return ziran_webp_chunk(iter, fourcc, chunk_number);
}

WEBP_EXTERN int WebPDemuxNextChunk(WebPChunkIterator *iter) {
  return iter && iter->chunk.bytes &&
         ziran_webp_chunk(iter, iter->chunk.bytes - 8, iter->chunk_num + 1);
}

WEBP_EXTERN int WebPDemuxPrevChunk(WebPChunkIterator *iter) {
  return iter && iter->chunk_num > 1 &&
         ziran_webp_chunk(iter, iter->chunk.bytes - 8, iter->chunk_num - 1);
}

WEBP_EXTERN void WebPDemuxReleaseChunkIterator(WebPChunkIterator *iter) {
  (void)iter;
}
#endif
