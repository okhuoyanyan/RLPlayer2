package main

/*
#include <stdlib.h>
*/
import "C"

import (
	"context"
	"errors"
	"fmt"
	"io"
	"net/http"
	"path"
	"strings"
	"sync"
	"time"
	"unsafe"

	"github.com/OpenListTeam/OpenList/v4/internal/loopbackhttp"
	"github.com/OpenListTeam/OpenList/v4/internal/model"
	"github.com/OpenListTeam/OpenList/v4/pkg/http_range"
)

// A redirect may point at a CDN. Only representation and range headers may cross origins.
var cloudHTTP = &http.Client{Transport: loopbackhttp.Transport(nil), CheckRedirect: func(req *http.Request, via []*http.Request) error {
	if len(via) >= 10 {
		return errors.New("网盘重定向次数过多")
	}
	last := via[len(via)-1]
	first := via[0]
	if !strings.EqualFold(req.URL.Host, first.URL.Host) || req.URL.Scheme != first.URL.Scheme ||
		!strings.EqualFold(req.URL.Host, last.URL.Host) || req.URL.Scheme != last.URL.Scheme {
		if last.URL.Scheme == "https" && req.URL.Scheme != "https" {
			return errors.New("网盘重定向降低了连接安全性")
		}
		header := make(http.Header)
		for _, key := range []string{"Range", "If-Match", "Accept-Encoding", "User-Agent"} {
			if v := last.Header.Get(key); v != "" {
				header.Set(key, v)
			}
		}
		req.Header = header
	}
	return nil
}}

type rangeFile struct {
	mu          sync.Mutex
	mount       *storageHandle
	link        *model.Link
	resolvedURL string
	size        int64
	etag        string
	rel         string
	version     objectVersion
	mobile      *downloadWindow
}

// A mobile reader can continue through a bounded upstream response as the
// decoder asks for adjacent bytes. The body stays on the network while idle.
type downloadWindow struct {
	ctx       context.Context
	cancel    context.CancelFunc
	body      io.ReadCloser
	next, end int64
	chunked   bool
}

const mobileWindowBytes = 8 << 20

var (
	readersMu       sync.Mutex
	readers         = make(map[int]*rangeFile)
	nextReader      = 1
	errNoRange      = errors.New("网盘未提供分段下载")
	errDownloadAuth = errors.New("网盘下载授权失效或拒绝访问")
)

//export rlcloud_prepare
func rlcloud_prepare(handle C.int, filePath *C.char) *C.char {
	h := acquire(int(handle))
	if h == nil {
		return jsonError("invalid handle")
	}
	defer h.release()
	rel, err := h.relative(C.GoString(filePath))
	if err != nil || rel == "" {
		return jsonError("网盘文件路径无效")
	}
	ext := strings.ToLower(path.Ext(rel))
	if ext == ".wav" || ext == ".wave" {
		rangeOK := h.local != nil || h.drv.Config().Name == "WebDav"
		if _, commercial := providers[h.drv.Config().Name]; commercial {
			ctx, cancel := context.WithTimeout(context.Background(), 12*time.Second)
			rangeOK, err = h.supportsRange(ctx, rel)
			cancel()
			if err != nil {
				return jsonError("无法验证网盘文件的分段下载能力")
			}
		}
		if rangeOK {
			return jsonValue(map[string]any{"ok": true, "path": sourceScheme + h.sourceID + "/" + rel, "mode": "range"})
		}
	}
	return fetchFile(h, rel)
}

func (h *storageHandle) supportsRange(ctx context.Context, rel string) (bool, error) {
	link, size, err := h.fileLink(ctx, rel)
	if err != nil {
		return false, err
	}
	defer link.Close()
	if _, native := link.RangeReader.(rcloneRangeReader); native && size > 1 {
		r := rangeFile{link: link, size: size}
		var probe [1]byte
		err := r.read(ctx, size-1, probe[:])
		if errors.Is(err, errNoRange) {
			return false, nil
		}
		return err == nil, err
	}
	// Provider-specific readers may emulate Range by discarding a full response.
	// Advertise streaming only when the actual HTTP download endpoint proves it.
	if size <= 0 || link.URL == "" || link.RangeReader != nil {
		return false, nil
	}
	r := rangeFile{link: link, size: size}
	var probe [1]byte
	err = r.read(ctx, 0, probe[:])
	if errors.Is(err, errNoRange) {
		return false, nil
	}
	return err == nil, err
}

// The binary ABI copies bytes into the caller's buffer. A nil error string means
// success; other returned strings are released with rlcloud_free_string.
//
//export rlcloud_open_read
func rlcloud_open_read(handle C.int, filePath *C.char, id *C.int, size *C.longlong) *C.char {
	if id == nil || size == nil {
		return C.CString("无效的读取参数")
	}
	*id, *size = 0, 0
	h := acquire(int(handle))
	if h == nil {
		return C.CString("网盘尚未挂载")
	}
	rel, err := h.relative(C.GoString(filePath))
	if err != nil {
		h.release()
		return C.CString(err.Error())
	}
	ctx, cancel := context.WithTimeout(context.Background(), 25*time.Second)
	defer cancel()
	link, length, version, err := h.openFileLink(ctx, rel)
	if err != nil {
		h.release()
		return C.CString("无法打开网盘文件或取得分段下载地址")
	}
	if length < 0 || (link.URL == "" && link.RangeReader == nil) {
		link.Close()
		h.release()
		return C.CString("网盘没有提供可定位的文件")
	}
	readersMu.Lock()
	i := nextReader
	nextReader++
	readers[i] = &rangeFile{mount: h, link: link, size: length, rel: rel, version: version}
	readersMu.Unlock()
	*id, *size = C.int(i), C.longlong(length)
	return nil
}

//export rlcloud_close_read
func rlcloud_close_read(id C.int) {
	readersMu.Lock()
	r := readers[int(id)]
	delete(readers, int(id))
	readersMu.Unlock()
	if r != nil {
		r.mu.Lock()
		defer r.mu.Unlock()
		r.closeWindow()
		_ = r.link.Close()
		r.link = nil
		r.mount.release()
	}
}

func (r *rangeFile) read(ctx context.Context, pos int64, dst []byte) error {
	return r.readWith(ctx, pos, dst, r.readOnce)
}

func (r *rangeFile) readWith(ctx context.Context, pos int64, dst []byte,
	read func(context.Context, int64, []byte, bool) error) error {
	r.mu.Lock()
	defer r.mu.Unlock()
	err := read(ctx, pos, dst, false)
	if !errors.Is(err, errDownloadAuth) || r.mount == nil || r.version.id == "" || r.link.RangeReader != nil {
		return err
	}
	if _, commercial := providers[r.mount.drv.Config().Name]; !commercial {
		return err
	}
	r.mount.invalidateCachedLink(ctx, r.rel)
	link, size, version, renewal := r.mount.openFileLink(ctx, r.rel)
	if renewal != nil {
		return errors.New("无法续签网盘的分段下载地址")
	}
	if size != r.size || version != r.version || link.URL == "" || link.RangeReader != nil {
		link.Close()
		return errors.New("续签时网盘文件已更改或不可分段读取")
	}
	previous := r.link
	r.link = link
	r.resolvedURL = ""
	if err = read(ctx, pos, dst, true); err != nil {
		r.link = previous
		link.Close()
		return err
	}
	previous.Close()
	return nil
}

func (r *rangeFile) openHTTPRange(ctx context.Context, span http_range.Range, renewed bool) (*http.Response, error) {
	doRequest := func(rawURL string) (*http.Response, error) {
		req, err := http.NewRequestWithContext(ctx, http.MethodGet, rawURL, nil)
		if err != nil {
			return nil, errors.New("网盘下载地址无效")
		}
		for k, values := range r.link.Header {
			for _, v := range values {
				req.Header.Add(k, v)
			}
		}
		req.Header.Set("Accept-Encoding", "identity")
		http_range.ApplyRangeToHttpHeader(span, req.Header)
		if r.etag != "" {
			req.Header.Set("If-Match", r.etag)
		}
		resp, err := cloudHTTP.Do(req)
		if err != nil {
			return nil, errors.New("网盘分段读取连接失败或超时")
		}
		reject := func(err error) (*http.Response, error) {
			resp.Body.Close()
			return nil, err
		}
		switch resp.StatusCode {
		case http.StatusOK, http.StatusRequestedRangeNotSatisfiable:
			return reject(errNoRange)
		case http.StatusUnauthorized, http.StatusForbidden:
			return reject(errDownloadAuth)
		case http.StatusPartialContent:
		default:
			return reject(fmt.Errorf("网盘未返回所需分段 (HTTP %d)", resp.StatusCode))
		}
		if !strings.EqualFold(resp.Header.Get("Content-Range"), span.ContentRange(r.size)) ||
			(resp.ContentLength >= 0 && resp.ContentLength != span.Length) ||
			(resp.Header.Get("Content-Encoding") != "" && !strings.EqualFold(resp.Header.Get("Content-Encoding"), "identity")) {
			return reject(errors.New("网盘返回的字节区间或文件大小不符"))
		}
		tag := resp.Header.Get("ETag")
		if r.etag != "" && (tag != "" || renewed) && tag != r.etag {
			return reject(errors.New("播放期间网盘文件已更改"))
		}
		if resp.Request != nil && resp.Request.URL != nil {
			if finalURL := resp.Request.URL.String(); finalURL != "" && finalURL != r.link.URL {
				r.resolvedURL = finalURL
			}
		}
		return resp, nil
	}
	if r.resolvedURL != "" {
		resp, err := doRequest(r.resolvedURL)
		if err == nil || errors.Is(err, errNoRange) {
			return resp, err
		}
		r.resolvedURL = ""
	}
	return doRequest(r.link.URL)
}

func (r *rangeFile) closeWindow() {
	if r.mobile != nil {
		r.mobile.cancel()
		r.mobile.body.Close()
		r.mobile = nil
	}
}

func (r *rangeFile) readMobileOnce(ctx context.Context, pos int64, dst []byte, renewed bool) error {
	n := int64(len(dst))
	if r.link == nil || r.link.RangeReader != nil || pos < 0 || n == 0 || n > r.size || pos > r.size-n {
		return r.readOnce(ctx, pos, dst, renewed)
	}
	if r.mobile != nil && (r.mobile.next != pos || pos+n > r.mobile.end || r.mobile.ctx.Err() != nil) {
		r.closeWindow()
	}
	if r.mobile == nil {
		size := min(r.size-pos, mobileWindowBytes)
		windowCtx, cancel := context.WithTimeout(context.Background(), 45*time.Second)
		stop := context.AfterFunc(ctx, cancel)
		resp, err := r.openHTTPRange(windowCtx, http_range.Range{Start: pos, Length: size}, renewed)
		stop()
		if err != nil {
			cancel()
			if errors.Is(err, errDownloadAuth) || size == n {
				return err
			}
			// Some servers reject long ranges but still accept this block.
			return r.readOnce(ctx, pos, dst, renewed)
		}
		r.mobile = &downloadWindow{windowCtx, cancel, resp.Body, pos, pos + size, resp.ContentLength < 0}
		if tag := resp.Header.Get("ETag"); strings.HasPrefix(tag, "\"") {
			r.etag = tag
		}
	}
	window := r.mobile
	stop := context.AfterFunc(ctx, window.cancel)
	defer stop()
	if _, err := io.ReadFull(window.body, dst); err != nil {
		r.closeWindow()
		return r.readOnce(ctx, pos, dst, renewed)
	}
	window.next += n
	if window.next == window.end {
		if window.chunked {
			var extra [1]byte
			if count, err := io.ReadFull(window.body, extra[:]); count != 0 || !errors.Is(err, io.EOF) {
				r.closeWindow()
				return errors.New("网盘分段实际长度不符")
			}
		}
		r.closeWindow()
	}
	return nil
}

func (r *rangeFile) readOnce(ctx context.Context, pos int64, dst []byte, renewed bool) error {
	n := int64(len(dst))
	if r.link == nil || pos < 0 || n > r.size || pos > r.size-n {
		return errors.New("读取区间超出网盘文件")
	}
	if n == 0 {
		return nil
	}
	span := http_range.Range{Start: pos, Length: n}
	var body io.ReadCloser
	if r.link.RangeReader != nil {
		stream, err := r.link.RangeReader.RangeRead(ctx, span)
		if err != nil {
			return errors.New("网盘分段读取失败")
		}
		body = stream
	} else {
		resp, err := r.openHTTPRange(ctx, span, renewed)
		if err != nil {
			return err
		}
		defer resp.Body.Close()
		tag := resp.Header.Get("ETag")
		if _, err = io.ReadFull(resp.Body, dst); err != nil {
			return errors.New("网盘分段传输提前结束")
		}
		if resp.ContentLength < 0 {
			var extra [1]byte
			if n, err := io.ReadFull(resp.Body, extra[:]); n != 0 || !errors.Is(err, io.EOF) {
				return errors.New("网盘分段实际长度不符")
			}
		}
		if strings.HasPrefix(tag, "\"") {
			r.etag = tag
		}
		return nil
	}
	defer body.Close()
	if _, err := io.ReadFull(body, dst); err != nil {
		return err
	}
	if _, native := r.link.RangeReader.(rcloneRangeReader); native {
		var extra [1]byte
		if n, err := io.ReadFull(body, extra[:]); n != 0 || !errors.Is(err, io.EOF) {
			return errNoRange
		}
	}
	return nil
}

//export rlcloud_read_at
func rlcloud_read_at(id C.int, pos C.longlong, dst unsafe.Pointer, length C.int) *C.char {
	return readAt(id, pos, dst, length, false)
}

//export rlcloud_read_mobile_at
func rlcloud_read_mobile_at(id C.int, pos C.longlong, dst unsafe.Pointer, length C.int) *C.char {
	return readAt(id, pos, dst, length, true)
}

func readAt(id C.int, pos C.longlong, dst unsafe.Pointer, length C.int, mobile bool) *C.char {
	if dst == nil || length <= 0 || length > 1<<20 {
		return C.CString("无效的网盘读取大小")
	}
	readersMu.Lock()
	r := readers[int(id)]
	readersMu.Unlock()
	if r == nil {
		return C.CString("网盘读取已结束")
	}
	ctx, cancel := context.WithTimeout(context.Background(), 25*time.Second)
	defer cancel()
	samples := unsafe.Slice((*byte)(dst), int(length))
	read := r.readOnce
	if mobile {
		read = r.readMobileOnce
	}
	if err := r.readWith(ctx, int64(pos), samples, read); err != nil {
		return C.CString(err.Error())
	}
	return nil
}
