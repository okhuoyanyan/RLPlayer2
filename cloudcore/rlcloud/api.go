package main

/*
#include <stdlib.h>
*/
import "C"

import (
	"context"
	"crypto/sha1"
	"encoding/hex"
	"encoding/json"
	"errors"
	"fmt"
	"io"
	"math"
	"net/http"
	"net/url"
	"os"
	"path"
	"path/filepath"
	"strconv"
	"strings"
	"sync"
	"sync/atomic"
	"time"
	"unsafe"

	"github.com/OpenListTeam/OpenList/v4/drivers/base"
	"github.com/OpenListTeam/OpenList/v4/internal/conf"
	"github.com/OpenListTeam/OpenList/v4/internal/driver"
	"github.com/OpenListTeam/OpenList/v4/internal/errs"
	"github.com/OpenListTeam/OpenList/v4/internal/loopbackhttp"
	"github.com/OpenListTeam/OpenList/v4/internal/model"
	"github.com/OpenListTeam/OpenList/v4/internal/op"
	"github.com/OpenListTeam/OpenList/v4/pkg/http_range"
	log "github.com/sirupsen/logrus"
)

type initConfig struct {
	Driver       string          `json:"driver"`
	Addition     json.RawMessage `json:"addition"`
	Root         string          `json:"root"`
	DataDir      string          `json:"data_dir"`
	MountID      string          `json:"mount_id"`
	StockRuntime *stockRuntime   `json:"stock_runtime"`
}

type storageHandle struct {
	drv           driver.Driver
	root          string
	dataDir       string
	sourceID      string
	local         *os.Root
	syncRoot      bool
	openListGrant bool
	refs          int        // under handlesMu; an open reader retains its mount across reset
	driverMu      sync.Mutex // driver object lookup, credential refresh, and snapshots
	scanMu        sync.Mutex
	cancelScan    context.CancelFunc
	inputTokens   map[string]string
}

var (
	handlesMu sync.Mutex
	handles   = map[int]*storageHandle{}
	nextID    = 1
	confOnce  sync.Once
)

func ensureConf(dataDir string) {
	if conf.Conf == nil {
		conf.Conf = conf.DefaultConfig(dataDir)
		conf.DataDir = dataDir
		conf.ConfigPath = filepath.Join(dataDir, "config.json")
	}
	// The embedded DLL must never write upstream logs, which may print token
	// transitions, signed URLs or provider responses. The host owns diagnostics.
	log.SetOutput(io.Discard)
	base.InitClient()
	base.RestyClient.SetLogger(log.StandardLogger())
	base.NoRedirectClient.SetLogger(log.StandardLogger())
	if loopbackhttp.Enabled() {
		for _, client := range []*http.Client{base.RestyClient.GetClient(), base.NoRedirectClient.GetClient(), base.HttpClient} {
			transport, _ := client.Transport.(*http.Transport)
			client.Transport = loopbackhttp.Transport(transport)
		}
	}
}

func acquire(id int) *storageHandle {
	handlesMu.Lock()
	defer handlesMu.Unlock()
	h := handles[id]
	if h != nil {
		h.refs++
	}
	return h
}

func (h *storageHandle) release() {
	handlesMu.Lock()
	h.refs--
	last := h.refs == 0
	handlesMu.Unlock()
	if last {
		ctx, cancel := context.WithTimeout(context.Background(), 10*time.Second)
		defer cancel()
		_ = h.drv.Drop(ctx)
		if h.local != nil {
			_ = h.local.Close()
		}
	}
}

func jsonError(format string, args ...interface{}) *C.char {
	b, _ := json.Marshal(map[string]interface{}{"ok": false, "error": fmt.Sprintf(format, args...)})
	return C.CString(string(b))
}

func jsonValue(v interface{}) *C.char {
	b, err := json.Marshal(v)
	if err != nil {
		return jsonError("marshal: %v", err)
	}
	return C.CString(string(b))
}

// New negative values extend the ABI; existing callers already treat any
// negative initializer return as failure.
const (
	openListReauthInitStatus           = -9
	openListPermissionInitStatus       = -10
	openListRateLimitInitStatus        = -11
	openListNetworkInitStatus          = -12
	openListAccessRejectedInitStatus   = -13
	openListRenewUnavailableInitStatus = -14
)
const openListReauthCode = "openlist_reauth_required"

func grantFailure(err error) (int, string) {
	switch {
	case errors.Is(err, errs.CloudReauth):
		return openListReauthInitStatus, openListReauthCode
	case errors.Is(err, errs.CloudRenewUnavailable):
		return openListRenewUnavailableInitStatus, "openlist_renew_unavailable"
	case errors.Is(err, errs.CloudAccessRejected):
		return openListAccessRejectedInitStatus, "openlist_access_rejected"
	case errors.Is(err, errs.CloudPermission):
		return openListPermissionInitStatus, "openlist_permission_denied"
	case errors.Is(err, errs.CloudRateLimit):
		return openListRateLimitInitStatus, "openlist_rate_limited"
	case errors.Is(err, errs.CloudNetwork), errs.CloudTransportFailure(err) == errs.CloudNetwork:
		return openListNetworkInitStatus, "openlist_network_error"
	}
	return -6, "openlist_upstream_error"
}

func directoryFailure(err error, fallback string, grant bool) map[string]any {
	if errors.Is(err, errOpenListReauth) {
		return map[string]any{"ok": false, "code": openListReauthCode, "error": errOpenListReauth.Error()}
	}
	if grant || errors.Is(err, errs.CloudNetwork) || errors.Is(err, errs.CloudRateLimit) {
		_, code := grantFailure(err)
		return map[string]any{"ok": false, "code": code, "error": fallback}
	}
	return map[string]any{"ok": false, "error": fallback}
}

func directoryError(err error, fallback string, grant bool) *C.char {
	return jsonValue(directoryFailure(err, fallback, grant))
}

//export rlcloud_version
func rlcloud_version() *C.char {
	return C.CString("rlcloud 0.2.0 / OpenList v4.2.10")
}

//export rlcloud_openlist_available
func rlcloud_openlist_available() C.int {
	for _, name := range []string{openListReadName, "BaiduNetdisk", "115 Open"} {
		if _, err := op.GetDriver(name); err != nil {
			return 0
		}
	}
	return 1
}

//export rlcloud_openlist_grant_supported
func rlcloud_openlist_grant_supported(provider *C.char) C.int {
	if provider == nil {
		return 0
	}
	grant, ok := openListGrants[C.GoString(provider)]
	if !ok {
		return 0
	}
	if grant.driver == aliStockName && !stockChecksAvailable {
		return 0
	}
	if _, err := op.GetDriver(grant.driver); err != nil {
		return 0
	}
	return 1
}

//export rlcloud_init
func rlcloud_init(cfgJSON *C.char) C.int {
	if cfgJSON == nil {
		return -1
	}
	var cfg initConfig
	if err := json.Unmarshal([]byte(C.GoString(cfgJSON)), &cfg); err != nil {
		return -2
	}
	if cfg.Driver == "" || len(cfg.Addition) == 0 {
		return -3
	}
	h, code := openStorage(cfg)
	if code != 0 {
		return C.int(code)
	}
	handlesMu.Lock()
	id := nextID
	nextID++
	handles[id] = h
	handlesMu.Unlock()
	return C.int(id)
}

func openStorage(cfg initConfig) (*storageHandle, int) {
	if cfg.DataDir == "" {
		exe, err := os.Executable()
		if err != nil {
			return nil, -3
		}
		cfg.DataDir = filepath.Join(filepath.Dir(exe), "data")
	}
	confOnce.Do(func() { ensureConf(cfg.DataDir) })
	ctor, err := op.GetDriver(cfg.Driver)
	if err != nil {
		return nil, -4
	}
	d := ctor()
	storage := model.Storage{
		Embedded:  true,
		MountPath: "/",
		Driver:    cfg.Driver,
	}
	d.SetStorage(storage)
	input, err := driverConfig(d, cfg)
	if err != nil {
		return nil, -5
	}
	var source struct {
		AuthSource string `json:"auth_source"`
	}
	_ = json.Unmarshal(cfg.Addition, &source)
	grant := source.AuthSource == "openlist"
	if stock, ok := d.(*aliStock); ok {
		stock.runtime, stock.mountID = cfg.StockRuntime, cfg.MountID
	}
	ctx, cancel := context.WithTimeout(context.Background(), 30*time.Second)
	defer cancel()
	if err := d.Init(ctx); err != nil {
		if errors.Is(err, errOpenListReauth) {
			return nil, openListReauthInitStatus
		}
		if grant {
			status, _ := grantFailure(err)
			return nil, status
		}
		return nil, -6
	}
	h, err := newStorage(d, cfg)
	if err != nil {
		_ = d.Drop(ctx)
		return nil, -7
	}
	h.openListGrant = grant
	h.inputTokens = make(map[string]string)
	for _, key := range rotationKeys(cfg.Driver, grant) {
		h.inputTokens[key] = input[key]
	}
	return h, 0
}

//export rlcloud_config_snapshot
func rlcloud_config_snapshot(handle C.int) *C.char {
	h := acquire(int(handle))
	if h == nil {
		return jsonError("invalid handle")
	}
	defer h.release()
	addition, err := h.rotatedTokens()
	if err != nil {
		return jsonError("无法读取网盘授权更新")
	}
	return jsonValue(map[string]any{"ok": true, "addition": addition})
}

//export rlcloud_source_id
func rlcloud_source_id(config *C.char) *C.char {
	if config == nil {
		return jsonError("无效的网盘身份配置")
	}
	var cfg initConfig
	if json.Unmarshal([]byte(C.GoString(config)), &cfg) != nil {
		return jsonError("无效的网盘身份配置")
	}
	if _, commercial := providers[cfg.Driver]; commercial && cfg.MountID == "" {
		return jsonError("网盘身份未保存")
	}
	ctor, err := op.GetDriver(cfg.Driver)
	if err != nil {
		return jsonError("不支持的网盘身份")
	}
	d := ctor()
	if _, err := driverConfig(d, cfg); err != nil {
		return jsonError("无效的网盘身份配置")
	}
	return jsonValue(map[string]any{"ok": true, "sourceId": storageSourceID(d, cfg, storageRoot(d, cfg.Root))})
}

//export rlcloud_close
func rlcloud_close(handle C.int) C.int {
	handlesMu.Lock()
	h, ok := handles[int(handle)]
	if ok {
		delete(handles, int(handle))
	}
	handlesMu.Unlock()
	if !ok {
		return -1
	}
	h.release()
	return 0
}

//export rlcloud_list
func rlcloud_list(handle C.int, relPath *C.char) *C.char {
	h := acquire(int(handle))
	if h == nil {
		return jsonError("invalid handle")
	}
	defer h.release()
	rel, err := h.relative(C.GoString(relPath))
	if err != nil {
		return jsonError("%v", err)
	}
	ctx, cancel := context.WithTimeout(context.Background(), 60*time.Second)
	defer cancel()
	h.driverMu.Lock()
	defer h.driverMu.Unlock()
	dir, err := h.object(ctx, rel)
	if err != nil {
		return directoryError(err, "无法读取网盘目录", h.openListGrant)
	}
	if !dir.IsDir() {
		return jsonError("所选条目不是目录")
	}
	var objs []model.Obj
	if h.syncRoot {
		objs, err = h.listSyncRoot(rel)
	} else {
		objs, err = h.drv.List(ctx, dir, model.ListArgs{ReqPath: "/" + rel, Refresh: true})
	}
	if err != nil {
		return directoryError(err, "无法列出网盘文件", h.openListGrant)
	}
	return jsonValue(directoryResult(rel, objs, 0, -1, ""))
}

//export rlcloud_scan_page
func rlcloud_scan_page(handle C.int, relPath *C.char, position C.int, cancellable C.int) *C.char {
	h := acquire(int(handle))
	if h == nil {
		return jsonError("invalid handle")
	}
	defer h.release()
	rel, err := h.relative(C.GoString(relPath))
	if err != nil || position < 0 {
		return jsonError("无效的网盘目录或分页")
	}
	paged, ok := h.drv.(interface {
		ListScanPage(context.Context, string, int) ([]model.Obj, int, int, error)
	})
	if !ok {
		if position != 0 {
			return jsonError("该网盘目录不支持分页")
		}
		return rlcloud_list(handle, relPath)
	}
	return h.scanResponse(cancellable != 0, func(ctx context.Context) (map[string]any, error) {
		objs, next, total, err := paged.ListScanPage(ctx, path.Join(h.root, rel), int(position))
		if err != nil {
			return nil, err
		}
		result := directoryResult(rel, objs, next, total, "")
		if _, recursive := h.drv.(recursiveScanDriver); h.openListGrant && recursive {
			result["recursiveAvailable"] = true
		}
		return result, nil
	})
}

type recursiveScanDriver interface {
	ListTreePage(context.Context, string, uint64) ([]model.Obj, uint64, error)
}

//export rlcloud_scan_tree_page
func rlcloud_scan_tree_page(handle C.int, relPath *C.char, cursor *C.char) *C.char {
	h := acquire(int(handle))
	if h == nil {
		return jsonError("invalid handle")
	}
	defer h.release()
	paged, ok := h.drv.(recursiveScanDriver)
	if !ok || !h.openListGrant {
		return jsonError("该网盘不支持递归分页")
	}
	rel, err := h.relative(C.GoString(relPath))
	position, parseErr := strconv.ParseUint(C.GoString(cursor), 10, 64)
	if err != nil || parseErr != nil {
		return jsonError("无效的网盘目录或游标")
	}
	return h.scanResponse(true, func(ctx context.Context) (map[string]any, error) {
		objs, next, err := paged.ListTreePage(ctx, path.Join(h.root, rel), position)
		if err != nil {
			return nil, err
		}
		result := directoryResult(rel, objs, 0, -1, strings.TrimSuffix(h.root, "/")+"/")
		if next != 0 {
			result["nextCursor"] = strconv.FormatUint(next, 10)
		}
		return result, nil
	})
}

func (h *storageHandle) scanResponse(cancellable bool, read func(context.Context) (map[string]any, error)) *C.char {
	// These drivers resolve read-only folder pages directly and synchronize any
	// rotating credentials internally. A slow scan page must not own driverMu.
	ctx, cancel := context.WithTimeout(context.Background(), 15*time.Second)
	defer cancel()
	if cancellable {
		h.scanMu.Lock()
		if h.cancelScan != nil {
			h.scanMu.Unlock()
			return jsonError("已有网盘目录分页正在读取")
		}
		h.cancelScan = cancel
		h.scanMu.Unlock()
		defer func() {
			h.scanMu.Lock()
			h.cancelScan = nil
			h.scanMu.Unlock()
		}()
	}
	credentials, hasCredentialRotation := h.drv.(interface{ ListingCredentials() (string, string) })
	var access, refresh string
	if hasCredentialRotation {
		access, refresh = credentials.ListingCredentials()
	}
	result, err := read(ctx)
	if err != nil {
		if errors.Is(ctx.Err(), context.DeadlineExceeded) {
			result = map[string]any{"ok": false, "code": "scan_timeout", "error": "网盘目录分页响应超时"}
		} else {
			result = directoryFailure(err, "无法列出网盘文件", h.openListGrant)
		}
	}
	if hasCredentialRotation {
		if currentAccess, currentRefresh := credentials.ListingCredentials(); access != currentAccess || refresh != currentRefresh {
			result["credentialsChanged"] = true
		}
	}
	return jsonValue(result)
}

//export rlcloud_cancel_scan_page
func rlcloud_cancel_scan_page(handle C.int) {
	h := acquire(int(handle))
	if h == nil {
		return
	}
	defer h.release()
	h.scanMu.Lock()
	defer h.scanMu.Unlock()
	if h.cancelScan != nil {
		h.cancelScan()
	}
}

func directoryResult(rel string, objs []model.Obj, next, total int, mountPrefix string) map[string]any {
	type item struct {
		Name     string `json:"name"`
		Path     string `json:"path"`
		Rel      string `json:"rel"`
		Size     int64  `json:"size"`
		IsDir    bool   `json:"is_dir"`
		Modified string `json:"modified"`
		ID       string `json:"id"`
	}
	out := make([]item, 0, len(objs))
	for _, o := range objs {
		mod := ""
		if !o.ModTime().IsZero() {
			mod = o.ModTime().Format(time.RFC3339)
		}
		child := path.Join(rel, o.GetName())
		if mountPrefix != "" {
			child = strings.TrimPrefix(o.GetPath(), mountPrefix)
		}
		out = append(out, item{Name: o.GetName(), Path: o.GetPath(), Rel: child, Size: o.GetSize(), IsDir: o.IsDir(), Modified: mod, ID: o.GetID()})
	}
	result := map[string]any{"ok": true, "items": out, "path": "/" + rel}
	if next > 0 {
		result["nextOffset"] = next
	}
	if total >= 0 {
		result["total"] = total
	}
	return result
}

//export rlcloud_link
func rlcloud_link(handle C.int, filePath *C.char) *C.char {
	h := acquire(int(handle))
	if h == nil {
		return jsonError("invalid handle")
	}
	defer h.release()
	rel, err := h.relative(C.GoString(filePath))
	if err != nil {
		return jsonError("%v", err)
	}
	ctx, cancel := context.WithTimeout(context.Background(), 60*time.Second)
	defer cancel()
	link, size, err := h.fileLink(ctx, rel)
	if err != nil {
		return jsonError("无法取得网盘文件地址")
	}
	defer link.Close()
	res := map[string]interface{}{"ok": true, "content_length": size}
	// Browser diagnostics can inspect public DAV URLs. Signed/provider links
	// and headers containing credentials are consumed only inside the DLL.
	publicURL, parseErr := url.Parse(link.URL)
	if len(link.Header) > 0 {
		res["requires_headers"] = true
	} else if h.drv.Config().Name == "WebDav" && parseErr == nil &&
		publicURL.User == nil && publicURL.RawQuery == "" && publicURL.Fragment == "" {
		res["url"] = link.URL
	} else if link.URL != "" {
		res["private_link"] = true
	}
	if link.Expiration != nil {
		res["expires_seconds"] = int(link.Expiration.Seconds())
	}
	if link.URL == "" {
		res["reader"] = true
	}
	return jsonValue(res)
}

//export rlcloud_fetch
func rlcloud_fetch(handle C.int, filePath *C.char) *C.char {
	h := acquire(int(handle))
	if h == nil {
		return jsonError("invalid handle")
	}
	defer h.release()
	rel, err := h.relative(C.GoString(filePath))
	if err != nil {
		return jsonError("%v", err)
	}
	return fetchFile(h, rel)
}

func fetchFile(h *storageHandle, rel string) *C.char {
	return fetchFileBounded(h, rel, 10*time.Minute, 0)
}

//export rlcloud_fetch_mobile
func rlcloud_fetch_mobile(handle C.int, filePath *C.char) *C.char {
	h := acquire(int(handle))
	if h == nil {
		return jsonError("invalid handle")
	}
	defer h.release()
	rel, err := h.relative(C.GoString(filePath))
	if err != nil || rel == "" {
		return jsonError("网盘文件路径无效")
	}
	return fetchFileBounded(h, rel, 8*time.Second, 256<<20)
}

func fetchFileBounded(h *storageHandle, rel string, timeout time.Duration, limit int64) *C.char {
	ctx, cancel := context.WithTimeout(context.Background(), timeout)
	defer cancel()
	return fetchFileContext(ctx, h, rel, limit, nil)
}

func fetchFileContext(ctx context.Context, h *storageHandle, rel string, limit int64, progress *preparationTransfer) *C.char {
	link, size, version, err := h.openFileLink(ctx, rel)
	if err != nil {
		return jsonError("无法取得网盘文件地址")
	}
	defer link.Close()
	if limit > 0 && (size <= 0 || size > limit) {
		return jsonError("网盘不支持分段读取，文件超出手机播放缓存上限")
	}
	cacheDir := filepath.Join(h.dataDir, "cloudcache")
	if err := os.MkdirAll(cacheDir, 0o755); err != nil {
		return jsonError("cache dir: %v", err)
	}
	identity := h.sourceID + "\n" + rel
	if limit > 0 {
		identity += fmt.Sprintf("\nmobile\n%d\n%s\n%s\n%s", size, version.id, version.modified, version.checksums)
	}
	key := sha1.Sum([]byte(identity))
	cachePath := filepath.Join(cacheDir, hex.EncodeToString(key[:8])+"-"+cacheLeaf(rel))
	if progress != nil {
		if size <= 0 {
			return jsonError("网盘未提供音频文件大小")
		}
		progress.total.Store(size)
		if preparedCacheValid(cachePath, size, version) {
			progress.received.Store(size)
			return jsonValue(map[string]interface{}{"ok": true, "mode": "cache", "path": cachePath, "size": size, "reused": true})
		}
		if err := checkPreparationSpace(cacheDir, size); err != nil {
			return jsonError("%s", err.Error())
		}
	}
	if limit > 0 {
		if cached, err := os.Stat(cachePath); err == nil && cached.Mode().IsRegular() &&
			cached.Size() == size && time.Since(cached.ModTime()) < time.Minute {
			return jsonValue(map[string]interface{}{"ok": true, "mode": "cache", "path": cachePath, "size": size, "reused": true})
		}
	}
	const parallelThreshold int64 = 4 * 1024 * 1024
	const firstChunkLen int64 = 2 * 1024 * 1024
	out, err := os.CreateTemp(cacheDir, ".rlcloud-*.part")
	if err != nil {
		return jsonError("cache create: %v", err)
	}
	tmp := out.Name()
	defer os.Remove(tmp)

	var n int64
	var copyErr error
	doneParallel := false

	if link.URL != "" && limit == 0 && size > parallelThreshold {
		req, reqErr := http.NewRequestWithContext(ctx, "GET", link.URL, nil)
		if reqErr != nil {
			_ = out.Close()
			return jsonError("request: %v", reqErr)
		}
		for k, vs := range link.Header {
			for _, v := range vs {
				req.Header.Add(k, v)
			}
		}
		req.Header.Set("Range", fmt.Sprintf("bytes=0-%d", firstChunkLen-1))
		resp, doErr := cloudHTTP.Do(req)
		if doErr != nil {
			_ = out.Close()
			return jsonError("无法连接网盘下载地址")
		}
		if resp.StatusCode == http.StatusPartialContent {
			chunkURL := link.URL
			if resp.Request != nil && resp.Request.URL != nil {
				if finalURL := resp.Request.URL.String(); finalURL != "" {
					chunkURL = finalURL
				}
			}
			var output io.Writer = out
			if progress != nil {
				output = io.MultiWriter(out, progress)
			}
			n0, cErr := io.Copy(output, io.LimitReader(resp.Body, firstChunkLen+1))
			_ = resp.Body.Close()
			if cErr != nil {
				_ = out.Close()
				return jsonError("cache copy: %v", cErr)
			}
			if n0 == firstChunkLen {
				doneParallel = true
				chunkSize := int64(2 * 1024 * 1024)
				if size > 128*1024*1024 {
					chunkSize = 4 * 1024 * 1024
				}
				type chunkRange struct {
					start int64
					end   int64
				}
				jobs := make(chan chunkRange, 16)
				var totalAtomic atomic.Int64
				totalAtomic.Store(n0)
				pCtx, pCancel := context.WithCancel(ctx)
				defer pCancel()
				var errMu sync.Mutex
				var firstErr error
				setErr := func(e error) {
					if e == nil {
						return
					}
					errMu.Lock()
					if firstErr == nil {
						firstErr = e
					}
					errMu.Unlock()
					pCancel()
				}
				workerCount := 4
				if sized, ok := h.drv.(interface{ ConcurrentWorkers() int }); ok {
					workerCount = max(1, min(8, sized.ConcurrentWorkers()))
				} else if h.drv.Config().Name == "BaiduNetdisk" {
					workerCount = 2
				}
				var wg sync.WaitGroup
				for w := 0; w < workerCount; w++ {
					wg.Add(1)
					go func() {
						defer wg.Done()
						buf := make([]byte, 64*1024)
						for cr := range jobs {
							if pCtx.Err() != nil {
								return
							}
							var lastErr error
							okChunk := false
							for attempt := 0; attempt < 2 && pCtx.Err() == nil; attempt++ {
								targetURL := chunkURL
								if attempt > 0 {
									targetURL = link.URL
								}
								creq, ce := http.NewRequestWithContext(pCtx, "GET", targetURL, nil)
								if ce != nil {
									lastErr = fmt.Errorf("request: %v", ce)
									break
								}
								for k, vs := range link.Header {
									for _, v := range vs {
										creq.Header.Add(k, v)
									}
								}
								creq.Header.Set("Range", fmt.Sprintf("bytes=%d-%d", cr.start, cr.end))
								cresp, ce := cloudHTTP.Do(creq)
								if ce != nil {
									lastErr = fmt.Errorf("无法连接网盘下载地址")
									continue
								}
								if cresp.StatusCode != http.StatusPartialContent {
									code := cresp.StatusCode
									_ = cresp.Body.Close()
									lastErr = fmt.Errorf("http status: %d", code)
									if code == http.StatusTooManyRequests || code >= 500 {
										continue
									}
									break
								}
								off := cr.start
								limitPos := cr.end + 1
								var readErr error
								for off < limitPos {
									want := len(buf)
									if int64(want) > limitPos-off {
										want = int(limitPos - off)
									}
									nr, re := cresp.Body.Read(buf[:want])
									if nr > 0 {
										if _, we := out.WriteAt(buf[:nr], off); we != nil {
											readErr = fmt.Errorf("cache write: %v", we)
											break
										}
										off += int64(nr)
										totalAtomic.Add(int64(nr))
										if progress != nil {
											_, _ = progress.Write(buf[:nr])
										}
									}
									if re == io.EOF {
										break
									}
									if re != nil {
										readErr = fmt.Errorf("cache copy: %v", re)
										break
									}
								}
								_ = cresp.Body.Close()
								if readErr == nil && off == limitPos {
									okChunk = true
									break
								}
								if readErr != nil {
									lastErr = readErr
								} else {
									lastErr = fmt.Errorf("分段长度不符：收到 %d，预期 %d", off-cr.start, limitPos-cr.start)
								}
							}
							if !okChunk {
								if lastErr == nil {
									lastErr = fmt.Errorf("网盘分段下载失败")
								}
								setErr(lastErr)
								return
							}
						}
					}()
				}
			enqueueLoop:
				for pos := n0; pos < size; pos += chunkSize {
					end := pos + chunkSize - 1
					if end >= size {
						end = size - 1
					}
					select {
					case <-pCtx.Done():
						break enqueueLoop
					case jobs <- chunkRange{start: pos, end: end}:
					}
				}
				close(jobs)
				wg.Wait()
				n = totalAtomic.Load()
				copyErr = firstErr
			} else {
				copyErr = fmt.Errorf("首段长度不符：收到 %d，预期 %d", n0, firstChunkLen)
				doneParallel = true
				n = n0
			}
		} else if resp.StatusCode >= 200 && resp.StatusCode < 300 {
			defer resp.Body.Close()
			var content io.Reader = resp.Body
			if size >= 0 && size < math.MaxInt64 {
				content = io.LimitReader(resp.Body, size+1)
			}
			var output io.Writer = out
			if progress != nil {
				output = io.MultiWriter(out, progress)
			}
			n, copyErr = io.Copy(output, content)
			doneParallel = true
		} else {
			code := resp.StatusCode
			_ = resp.Body.Close()
			if code != http.StatusRequestedRangeNotSatisfiable {
				_ = out.Close()
				return jsonError("http status: %d", code)
			}
		}
	}

	if !doneParallel {
		var reader io.ReadCloser
		if link.URL != "" {
			req, reqErr := http.NewRequestWithContext(ctx, "GET", link.URL, nil)
			if reqErr != nil {
				_ = out.Close()
				return jsonError("request: %v", reqErr)
			}
			for k, vs := range link.Header {
				for _, v := range vs {
					req.Header.Add(k, v)
				}
			}
			resp, doErr := cloudHTTP.Do(req)
			if doErr != nil {
				_ = out.Close()
				return jsonError("无法连接网盘下载地址")
			}
			if resp.StatusCode < 200 || resp.StatusCode >= 300 {
				_ = resp.Body.Close()
				_ = out.Close()
				return jsonError("http status: %d", resp.StatusCode)
			}
			reader = resp.Body
		} else if link.RangeReader != nil {
			r, rErr := link.RangeReader.RangeRead(ctx, http_range.Range{Start: 0, Length: size})
			if rErr != nil {
				_ = out.Close()
				return jsonError("网盘下载失败")
			}
			reader = r
		} else {
			_ = out.Close()
			return jsonError("link has no URL or reader")
		}
		defer reader.Close()
		var content io.Reader = reader
		if size >= 0 && size < math.MaxInt64 {
			content = io.LimitReader(reader, size+1)
		}
		var output io.Writer = out
		if progress != nil {
			output = io.MultiWriter(out, progress)
		}
		n, copyErr = io.Copy(output, content)
	}
	closeErr := out.Close()
	if copyErr != nil {
		return jsonError("%v", copyErr)
	}
	if size >= 0 && n != size {
		return jsonError("文件长度不符：收到 %d，预期 %d", n, size)
	}
	if closeErr != nil {
		return jsonError("cache close: %v", closeErr)
	}
	if ctx.Err() != nil {
		return jsonError("网盘音频准备已取消")
	}
	if err := os.Rename(tmp, cachePath); err != nil {
		if progress != nil && preparedCacheValid(cachePath, size, version) {
			return jsonValue(map[string]interface{}{"ok": true, "mode": "cache", "path": cachePath, "size": size, "reused": true})
		}
		return jsonError("cache rename: %v", err)
	}
	if progress != nil {
		rememberPreparedCache(cachePath, version)
	}
	return jsonValue(map[string]interface{}{"ok": true, "mode": "cache", "path": cachePath, "size": n})
}

func cacheLeaf(rel string) string {
	name := strings.TrimRight(path.Base(rel), " .")
	name = strings.Map(func(c rune) rune {
		if c < 32 || strings.ContainsRune(`<>:"/\|?*`, c) {
			return '_'
		}
		return c
	}, name)
	if name == "" {
		return "cloud.bin"
	}
	if chars := []rune(name); len(chars) > 120 {
		ext := filepath.Ext(name)
		if len(ext) > 12 {
			ext = ".bin"
		}
		name = string(chars[:100]) + ext
	}
	return name
}

func prewarmStorageLinks(ctx context.Context, h *storageHandle, rawPaths []string) (int, error) {
	if h == nil || h.local != nil || len(rawPaths) == 0 {
		return 0, nil
	}
	prewarmer, ok := h.drv.(linkPrewarmer)
	if !ok {
		return 0, nil
	}
	clean := make([]string, 0, len(rawPaths))
	for _, p := range rawPaths {
		rel, err := h.relative(p)
		if err == nil && rel != "" {
			clean = append(clean, path.Join("/", h.root, rel))
		}
	}
	if len(clean) == 0 {
		return 0, nil
	}
	if err := prewarmer.PrewarmLinks(ctx, clean); err != nil {
		return 0, err
	}
	return len(clean), nil
}

//export rlcloud_prewarm_links
func rlcloud_prewarm_links(handle C.int, pathsJson *C.char) *C.char {
	h := acquire(int(handle))
	if h == nil {
		return jsonError("invalid handle")
	}
	defer h.release()
	if h.local != nil || pathsJson == nil {
		return jsonValue(map[string]any{"ok": true, "prewarmed": 0})
	}
	var rawPaths []string
	if err := json.Unmarshal([]byte(C.GoString(pathsJson)), &rawPaths); err != nil {
		return jsonError("无效的路径清单")
	}
	ctx, cancel := context.WithTimeout(context.Background(), 25*time.Second)
	defer cancel()
	n, err := prewarmStorageLinks(ctx, h, rawPaths)
	if err != nil {
		return jsonValue(directoryFailure(err, "无法预热网盘文件地址", h.openListGrant))
	}
	return jsonValue(map[string]any{"ok": true, "prewarmed": n})
}

//export rlcloud_driver_names
func rlcloud_driver_names() *C.char {
	return jsonValue(map[string]interface{}{"ok": true, "drivers": op.GetDriverNames()})
}

//export rlcloud_free_string
func rlcloud_free_string(p *C.char) {
	if p != nil {
		C.free(unsafe.Pointer(p))
	}
}

func main() {}
