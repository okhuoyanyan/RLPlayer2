package main

/*
#include <stdlib.h>
*/
import "C"

import (
	"context"
	"crypto/sha256"
	"encoding/binary"
	"encoding/json"
	"errors"
	"fmt"
	"os"
	"path"
	"strings"
	"sync"
	"sync/atomic"
	"time"
	"unsafe"

	"github.com/shirou/gopsutil/v4/disk"
)

type preparationTransfer struct {
	ctx      context.Context
	cancel   context.CancelFunc
	lastData atomic.Int64
	lastPoll atomic.Int64
	received atomic.Int64
	total    atomic.Int64
	mu       sync.Mutex
	state    string
	result   map[string]interface{}
}

var preparations = struct {
	sync.Mutex
	next  int
	tasks map[int]*preparationTransfer
	lanes chan struct{}
}{next: 1, tasks: make(map[int]*preparationTransfer), lanes: make(chan struct{}, 2)}

func preparedCacheValid(cachePath string, size int64, version objectVersion) bool {
	info, err := os.Lstat(cachePath)
	if err != nil || !info.Mode().IsRegular() || info.Size() != size {
		return false
	}
	proof, proofErr := os.ReadFile(cachePath + ".version")
	if proofErr == nil {
		return string(proof) == preparedCacheProof(info, version) &&
			(version.id != "" || !knownCacheTime(version).IsZero() || time.Since(info.ModTime()) < 2*time.Minute)
	}
	modified := knownCacheTime(version)
	return !modified.IsZero() && !info.ModTime().Before(modified)
}

func knownCacheTime(version objectVersion) time.Time {
	modified, timeErr := time.Parse(time.RFC3339Nano, version.modified)
	if timeErr != nil {
		return time.Time{}
	}
	return modified
}

func preparedCacheProof(info os.FileInfo, version objectVersion) string {
	digest := sha256.Sum256(fmt.Appendf(nil, "%d:%d\n%s\n%s\n%s", info.Size(), info.ModTime().UnixNano(),
		version.id, version.modified, version.checksums))
	return fmt.Sprintf("%x", digest)
}

func rememberPreparedCache(cachePath string, version objectVersion) {
	if info, err := os.Lstat(cachePath); err == nil && info.Mode().IsRegular() {
		_ = os.WriteFile(cachePath+".version", []byte(preparedCacheProof(info, version)), 0o600)
	}
}

func checkPreparationSpace(folder string, size int64) error {
	free, err := disk.Usage(folder)
	if err != nil {
		return errors.New("无法确认网盘缓存盘剩余空间")
	}
	if free.Free < uint64(size)+(64<<20) {
		return errors.New("网盘缓存盘剩余空间不足")
	}
	return nil
}

func (p *preparationTransfer) Write(data []byte) (int, error) {
	p.received.Add(int64(len(data)))
	p.lastData.Store(time.Now().UnixNano())
	return len(data), nil
}

const (
	dsfProbeHeaderBytes = 92
	dsdSpeedProbeOffset = 256 << 10
	dsdSpeedProbeBytes  = 1 << 20
)

// The range decision only needs the byte rate of a standard one-bit DSF.
// Unrecognised or incomplete layouts still get the regular download path.
func dsfProbeByteRate(header []byte, size int64) int64 {
	if len(header) < dsfProbeHeaderBytes || size < dsfProbeHeaderBytes {
		return 0
	}
	u32 := binary.LittleEndian.Uint32
	u64 := binary.LittleEndian.Uint64
	if string(header[:4]) != "DSD " || u64(header[4:]) != 28 ||
		u64(header[12:]) != uint64(size) || string(header[28:32]) != "fmt " ||
		u64(header[32:]) != 52 || u32(header[44:]) != 0 || u32(header[60:]) != 1 ||
		string(header[80:84]) != "data" {
		return 0
	}
	channels, rate, block := uint64(u32(header[52:])), uint64(u32(header[56:])), uint64(u32(header[72:]))
	samples, dataChunk := u64(header[64:]), u64(header[84:])
	if channels == 0 || channels > 8 || rate < 44100 || block == 0 || block > 1<<20 ||
		samples == 0 || dataChunk < 12 || dataChunk > uint64(size)-80 {
		return 0
	}
	// Check the padded blocks against the declared data size without overflowing.
	if (samples-1)/(8*block)+1 > (dataChunk-12)/(channels*block) {
		return 0
	}
	return int64((rate*channels + 7) / 8)
}

func (p *preparationTransfer) run(h *storageHandle, rel string, requireCache bool) {
	defer h.release()
	defer func() { <-preparations.lanes }()
	workerCtx, cancel := context.WithCancel(p.ctx)
	defer cancel()
	p.lastData.Store(time.Now().UnixNano())
	p.lastPoll.Store(time.Now().UnixNano())
	go func() {
		ticker := time.NewTicker(2 * time.Second)
		defer ticker.Stop()
		for {
			select {
			case <-workerCtx.Done():
				return
			case <-ticker.C:
				if requireCache && time.Since(time.Unix(0, p.lastPoll.Load())) > 30*time.Second {
					p.cancel()
					return
				}
				if time.Since(time.Unix(0, p.lastData.Load())) > 45*time.Second {
					cancel()
					return
				}
			}
		}
	}()
	var result map[string]interface{}
	ext := strings.ToLower(path.Ext(rel))
	_, commercial := providers[h.drv.Config().Name]
	streamableWav := ext == ".wav" || ext == ".wave"
	streamableDsd := ext == ".dsf" || ext == ".dff"
	if !requireCache && (streamableWav || streamableDsd) {
		ranged := h.local != nil || (streamableWav && h.drv.Config().Name == "WebDav")
		if commercial {
			ctx, done := context.WithTimeout(workerCtx, 12*time.Second)
			var err error
			link, sz, lerr := h.fileLink(ctx, rel)
			if lerr != nil {
				err = lerr
				ranged = false
			} else {
				if _, native := link.RangeReader.(rcloneRangeReader); native && sz > 1 {
					rf := rangeFile{link: link, size: sz}
					var probe [1]byte
					err = rf.read(ctx, sz-1, probe[:])
					if errors.Is(err, errNoRange) {
						err = nil
						ranged = false
					} else {
						ranged = err == nil
					}
				} else if sz <= 0 || link.URL == "" || link.RangeReader != nil {
					ranged = false
				} else {
					rf := rangeFile{link: link, size: sz}
					var header [dsfProbeHeaderBytes]byte
					initial := header[:1]
					if ext == ".dsf" {
						initial = header[:min(int64(len(header)), sz)]
					}
					err = rf.read(ctx, 0, initial)
					if errors.Is(err, errNoRange) {
						err = nil
						ranged = false
					} else {
						ranged = err == nil
					}
					timeout, speedLimit := 2500*time.Millisecond, 1450*time.Millisecond
					if ranged && ext == ".dsf" {
						bytesPerSecond := dsfProbeByteRate(initial, sz)
						if bytesPerSecond == 0 || sz <= dsdSpeedProbeOffset+dsdSpeedProbeBytes {
							ranged = false
						} else {
							speedLimit = min(timeout, dsdSpeedProbeBytes*time.Second/time.Duration(bytesPerSecond))
							timeout = speedLimit
						}
					}
					if ranged && streamableDsd && sz > dsdSpeedProbeOffset+dsdSpeedProbeBytes {
						// The initial range warms the redirect/TLS path before timing the payload.
						probeCtx, probeDone := context.WithTimeout(ctx, timeout)
						buf := make([]byte, dsdSpeedProbeBytes)
						startAt := time.Now()
						if rerr := rf.read(probeCtx, dsdSpeedProbeOffset, buf); rerr != nil || time.Since(startAt) > speedLimit {
							ranged = false
						}
						probeDone()
					}
				}
				_ = link.Close()
			}
			done()
			if err != nil {
				result = map[string]interface{}{"ok": false, "error": "无法验证网盘文件的分段下载能力"}
			}
		}
		if ranged {
			result = map[string]interface{}{"ok": true, "path": sourceScheme + h.sourceID + "/" + rel, "mode": "range"}
		}
	}
	if result == nil && workerCtx.Err() == nil {
		raw := fetchFileContext(workerCtx, h, rel, 0, p)
		_ = json.Unmarshal([]byte(C.GoString(raw)), &result)
		C.free(unsafe.Pointer(raw))
	}
	p.mu.Lock()
	defer p.mu.Unlock()
	switch {
	case p.ctx.Err() != nil:
		p.state = "cancelled"
	case workerCtx.Err() != nil:
		p.state = "error"
		p.result = map[string]interface{}{"error": "网盘下载长时间没有收到数据"}
	case result["ok"] == true:
		p.state = "ready"
		p.result = result
	default:
		p.state = "error"
		message, _ := result["error"].(string)
		switch message {
		case "网盘缓存盘剩余空间不足", "无法确认网盘缓存盘剩余空间", "网盘未提供音频文件大小",
			"无法验证网盘文件的分段下载能力", "无法取得网盘文件地址", "无法连接网盘下载地址":
		default:
			// Network errors may embed a signed URL, and file errors may
			// include a private local path. Neither belongs in playback status.
			message = "无法准备网盘音频，请检查网盘连接和缓存盘"
		}
		p.result = map[string]interface{}{"error": message}
	}
}

//export rlcloud_playback_begin
func rlcloud_playback_begin(handle C.int, filePath *C.char, requireCache C.int) C.int {
	select {
	case preparations.lanes <- struct{}{}:
	default:
		return 0
	}
	h := acquire(int(handle))
	if h == nil {
		<-preparations.lanes
		return 0
	}
	rel, err := h.relative(C.GoString(filePath))
	if err != nil || rel == "" {
		h.release()
		<-preparations.lanes
		return 0
	}
	ctx, cancel := context.WithCancel(context.Background())
	p := &preparationTransfer{ctx: ctx, cancel: cancel, state: "running"}
	preparations.Lock()
	id := preparations.next
	preparations.next++
	preparations.tasks[id] = p
	preparations.Unlock()
	go p.run(h, rel, requireCache != 0)
	return C.int(id)
}

func lookupPreparation(id C.int) *preparationTransfer {
	preparations.Lock()
	defer preparations.Unlock()
	return preparations.tasks[int(id)]
}

//export rlcloud_playback_status
func rlcloud_playback_status(id C.int) *C.char {
	p := lookupPreparation(id)
	if p == nil {
		return jsonValue(map[string]interface{}{"state": "cancelled", "bytes": 0, "total": 0})
	}
	p.lastPoll.Store(time.Now().UnixNano())
	p.mu.Lock()
	defer p.mu.Unlock()
	reply := map[string]interface{}{"state": p.state, "bytes": p.received.Load(), "total": p.total.Load()}
	for _, key := range []string{"mode", "path", "error", "reused"} {
		if value, present := p.result[key]; present {
			reply[key] = value
		}
	}
	return jsonValue(reply)
}

//export rlcloud_playback_cancel
func rlcloud_playback_cancel(id C.int) {
	if p := lookupPreparation(id); p != nil {
		p.cancel()
		p.mu.Lock()
		if p.state == "running" {
			p.state = "cancelled"
		}
		p.mu.Unlock()
	}
}

//export rlcloud_playback_close
func rlcloud_playback_close(id C.int) {
	preparations.Lock()
	p := preparations.tasks[int(id)]
	delete(preparations.tasks, int(id))
	preparations.Unlock()
	if p != nil {
		p.cancel()
	}
}
