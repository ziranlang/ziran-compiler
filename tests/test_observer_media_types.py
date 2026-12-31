#!/usr/bin/env python3
"""Exercise inherited timing, layout, media, error and scheduler declarations."""
import os
from pathlib import Path
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[3]
PROGRAM = '''
declare const resize: ResizeObserverEntry;
declare const intersection: IntersectionObserverEntry;
declare const paint: LargestContentfulPaint;
declare const timing: PerformancePaintTiming;
declare const locationError: GeolocationPositionError;
declare const mediaError: MediaError;
declare const scope: WindowOrWorkerGlobalScope;
declare const handle: FileSystemHandle;
const width: number = resize.contentBoxSize[0].inlineSize;
const bounds: DOMRectReadOnly | null = intersection.rootBounds;
const options: IntersectionObserverInit = {threshold: [0, 1], root: null};
const start: number = paint.startTime;
const presentation: number | null = timing.presentationTime;
const denied: 1 = locationError.PERMISSION_DENIED;
const unsupported: 4 = mediaError.MEDIA_ERR_SRC_NOT_SUPPORTED;
const config: MediaDecodingConfiguration = {type: 'file', keySystemConfiguration: {keySystem: 'local'}};
const metadata: MediaMetadataInit = {artwork: [{src: 'cover.png'}]};
const encode: VideoEncoderEncodeOptions = {avc: {quantizer: 5}};
const task: SchedulerPostTaskOptions = {priority: 'background'};
const pending: Promise<void> = scope.scheduler.yield();
const same: Promise<boolean> = handle.isSameEntry(handle);
'''
with tempfile.TemporaryDirectory() as folder:
    source = Path(folder) / 'observers.ts'
    for extra, diagnostic in [
        ('', None),
        ('resize.contentBoxSize[0].inlineSize = 3;', 'TS2540'),
        ('intersection.isIntersecting = true;', 'TS2540'),
        ('options.threshold = ["bad"];', 'TS2322'),
        ('paint.startTime = 2;', 'TS2540'),
        ('const wrong: string = timing.paintTime;', 'TS2322'),
        ('const wrong: 3 = locationError.PERMISSION_DENIED;', 'TS2322'),
        ('mediaError.code = 3;', 'TS2540'),
        ('config.type = "bad";', 'TS2322'),
        ('config.keySystemConfiguration = {};', 'TS2322'),
        ('metadata.artwork = [{src: false}];', 'TS2322'),
        ('encode.avc = {quantizer: "bad"};', 'TS2322'),
        ('task.priority = "bad";', 'TS2322'),
        ('scope.scheduler = scope.scheduler;', 'TS2540'),
        ('handle.name = "bad";', 'TS2540'),
    ]:
        source.write_text(PROGRAM + extra + '\n')
        result = subprocess.run([ROOT / 'build/ziran-compile', 'check', source],
                                env=dict(os.environ, ZIRAN_ROOT=str(ROOT)),
                                capture_output=True, text=True)
        assert result.returncode == int(bool(diagnostic)), (extra, result.stderr[:600])
        if diagnostic:
            assert diagnostic in result.stderr, (extra, result.stderr[:600])
print('PASS layout, paint, media, error and scheduler declarations')
