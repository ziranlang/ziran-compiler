#!/usr/bin/env python3
"""Check peer negotiation, encoded frames and inherited outbound stream stats."""
import os
from pathlib import Path
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[3]
PROGRAM = '''
declare const peer: RTCPeerConnection;
declare const audio: RTCEncodedAudioFrame;
declare const video: RTCEncodedVideoFrame;
declare const stats: RTCOutboundRtpStreamStats;
const gathering: RTCIceGatheringState = peer.iceGatheringState;
const local: RTCSessionDescription | null = peer.localDescription;
const pending: Promise<void> = peer.setLocalDescription();
const receiver: RTCRtpReceiver = peer.getReceivers()[0];
receiver.transform = null;
const sequence: number | undefined = audio.getMetadata().sequenceNumber;
const dependencies: number[] | undefined = video.getMetadata().dependencies;
const spatial: number | undefined = video.getMetadata().spatialIndex;
video.data = audio.data.slice(0, 1);
const sent: number | undefined = stats.bytesSent;
const durations: Record<string, number> | undefined = stats.qualityLimitationDurations;
'''
with tempfile.TemporaryDirectory() as folder:
    source = Path(folder) / 'rtc.ts'
    for extra, diagnostic in [
        ('', None),
        ('peer.iceGatheringState = "new";', 'TS2540'),
        ('peer.setRemoteDescription();', 'TS2554'),
        ('const wrong: string = video.getMetadata().spatialIndex!;', 'TS2322'),
        ('video.getMetadata().dependencies = ["bad"];', 'TS2322'),
        ('audio.getMetadata().dependencies;', 'TS2339'),
        ('video.timestamp = 42;', 'TS2540'),
        ('audio.data = "bad";', 'TS2322'),
        ('stats.qualityLimitationDurations = {cpu: "bad"};', 'TS2322'),
    ]:
        source.write_text(PROGRAM + extra + '\n')
        result = subprocess.run([ROOT / 'build/ziran-compile', 'check', source],
                                env=dict(os.environ, ZIRAN_ROOT=str(ROOT)),
                                capture_output=True, text=True)
        assert result.returncode == int(bool(diagnostic)), (extra, result.stderr[:600])
        if diagnostic:
            assert diagnostic in result.stderr, (extra, result.stderr[:600])
print('PASS WebRTC peer, encoded frame and outbound stats declarations')
