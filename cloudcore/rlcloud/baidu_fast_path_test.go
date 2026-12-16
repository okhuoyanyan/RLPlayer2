package main

import (
	"encoding/json"
	"net/http"
	"strings"
	"sync"
	"testing"
)

func TestBaiduFastLeafObjectLookupSkipsAncestorsAndCachesSiblings(t *testing.T) {
	const nestedDir = "/ROON/ROON #6/Sub/Artist/Album"
	const trackRel = "ROON/ROON #6/Sub/Artist/Album/01.flac"
	const coverRel = "ROON/ROON #6/Sub/Artist/Album/Cover.jpg"

	var listMu sync.Mutex
	listedDirs := []string{}
	filemetasCalls := 0
	installProviderTransport(t, transportFunc(func(req *http.Request) (*http.Response, error) {
		q := req.URL.Query()
		switch req.URL.Path {
		case "/rest/2.0/xpan/nas":
			return providerResponse(req, 200, "application/json", `{"errno":0,"vip_type":2}`), nil
		case "/rest/2.0/xpan/file":
			dir := q.Get("dir")
			listMu.Lock()
			listedDirs = append(listedDirs, dir)
			listMu.Unlock()
			if dir != nestedDir {
				t.Errorf("expected only leaf dir %q to be listed, got ancestor/other %q", nestedDir, dir)
			}
			body, _ := json.Marshal(map[string]any{
				"errno": 0,
				"list": []map[string]any{
					{"fs_id": 1001, "server_filename": "01.flac", "path": nestedDir + "/01.flac", "size": 1024, "isdir": 0},
					{"fs_id": 1002, "server_filename": "Cover.jpg", "path": nestedDir + "/Cover.jpg", "size": 512, "isdir": 0},
				},
			})
			return providerResponse(req, 200, "application/json", string(body)), nil
		case "/rest/2.0/xpan/multimedia":
			listMu.Lock()
			filemetasCalls++
			listMu.Unlock()
			fsids := q.Get("fsids")
			if fsids == "[1001]" {
				return providerResponse(req, 200, "application/json", `{"errno":0,"list":[{"dlink":"https://d.pcs.baidu.com/file/1001"}]}`), nil
			}
			return providerResponse(req, 200, "application/json", `{"errno":0,"list":[{"dlink":"https://d.pcs.baidu.com/file/1002"}]}`), nil
		default:
			t.Fatalf("unexpected Baidu path: %s", req.URL.Path)
			return nil, nil
		}
	}))

	h, status := openStorage(initConfig{
		Driver:  "BaiduNetdisk",
		Root:    "/",
		MountID: "fixture-fast-path",
		Addition: json.RawMessage(`{"auth_source":"openlist","refresh_token":"r","access_token":"a","download_api":"official"}`),
	})
	if status != 0 {
		t.Fatalf("openStorage status=%d", status)
	}
	defer h.release()

	// 1. Open track in nested 5-level dir: only 1 leaf list call expected.
	link1, sz1, _, err := h.openFileLink(t.Context(), trackRel)
	if err != nil || sz1 != 1024 || !strings.HasPrefix(link1.URL, "https://d.pcs.baidu.com/file/1001") {
		t.Fatalf("openFileLink(track) failed: link=%v sz=%d err=%v", link1, sz1, err)
	}
	_ = link1.Close()

	// 2. Open sibling cover & re-open track: ZERO extra directory list calls expected!
	link2, sz2, _, err := h.openFileLink(t.Context(), coverRel)
	if err != nil || sz2 != 512 || !strings.HasPrefix(link2.URL, "https://d.pcs.baidu.com/file/1002") {
		t.Fatalf("openFileLink(cover) failed: link=%v sz=%d err=%v", link2, sz2, err)
	}
	_ = link2.Close()

	// 3. Concurrent lookups across sibling files share cache safely.
	var wg sync.WaitGroup
	errs := make(chan error, 4)
	for range 4 {
		wg.Add(1)
		go func() {
			defer wg.Done()
			lk, _, _, e := h.openFileLink(t.Context(), trackRel)
			if e == nil && lk != nil {
				_ = lk.Close()
			}
			errs <- e
		}()
	}
	wg.Wait()
	close(errs)
	for e := range errs {
		if e != nil {
			t.Fatalf("concurrent openFileLink failed: %v", e)
		}
	}

	listMu.Lock()
	defer listMu.Unlock()
	if len(listedDirs) != 1 || listedDirs[0] != nestedDir {
		t.Fatalf("expected exactly 1 leaf directory list call, got %v", listedDirs)
	}
	if filemetasCalls != 6 {
		t.Fatalf("expected 6 fresh filemetas calls, got %d", filemetasCalls)
	}
}

func TestBaiduListTreePageSeedsObjCacheForZeroListOpen(t *testing.T) {
	const dir = "/ROON/ROON #6/Artist/Album"
	const trackRel = "ROON/ROON #6/Artist/Album/01.flac"

	fileListCalls := 0
	filemetasCalls := 0
	installProviderTransport(t, transportFunc(func(req *http.Request) (*http.Response, error) {
		switch req.URL.Path {
		case "/rest/2.0/xpan/nas":
			return providerResponse(req, 200, "application/json", `{"errno":0,"vip_type":2}`), nil
		case "/rest/2.0/xpan/multimedia":
			method := req.URL.Query().Get("method")
			if method == "listall" {
				body, _ := json.Marshal(map[string]any{
					"errno":    0,
					"has_more": 0,
					"list": []map[string]any{
						{"fs_id": 2001, "server_filename": "01.flac", "path": dir + "/01.flac", "size": 4096, "isdir": 0},
						{"fs_id": 2002, "server_filename": "Cover.jpg", "path": dir + "/Cover.jpg", "size": 512, "isdir": 0},
					},
				})
				return providerResponse(req, 200, "application/json", string(body)), nil
			}
			filemetasCalls++
			return providerResponse(req, 200, "application/json", `{"errno":0,"list":[{"dlink":"https://d.pcs.baidu.com/file/2001"}]}`), nil
		case "/rest/2.0/xpan/file":
			fileListCalls++
			return providerResponse(req, 500, "application/json", `{}`), nil
		default:
			t.Fatalf("unexpected Baidu path: %s", req.URL.Path)
			return nil, nil
		}
	}))

	h, status := openStorage(initConfig{
		Driver:  "BaiduNetdisk",
		Root:    "/",
		MountID: "fixture-tree-seed",
		Addition: json.RawMessage(`{"auth_source":"openlist","refresh_token":"r","access_token":"a","download_api":"official"}`),
	})
	if status != 0 {
		t.Fatalf("openStorage status=%d", status)
	}
	defer h.release()

	pager := h.drv.(baiduTreePager)
	objs, next, err := pager.ListTreePage(t.Context(), "/", 0)
	if err != nil || next != 0 || len(objs) != 2 {
		t.Fatalf("ListTreePage failed: objs=%d next=%d err=%v", len(objs), next, err)
	}
	link, sz, _, err := h.openFileLink(t.Context(), trackRel)
	if err != nil || sz != 4096 || !strings.HasPrefix(link.URL, "https://d.pcs.baidu.com/file/2001") {
		t.Fatalf("openFileLink after tree seed failed: link=%v sz=%d err=%v", link, sz, err)
	}
	_ = link.Close()
	if fileListCalls != 0 || filemetasCalls != 1 {
		t.Fatalf("expected 0 /xpan/file list calls and 1 filemetas call, got list=%d filemetas=%d", fileListCalls, filemetasCalls)
	}
}

func TestBaiduPrewarmLinks(t *testing.T) {
	const dir = "/ROON/Mix"
	const rel1 = "ROON/Mix/01.flac"
	const rel2 = "ROON/Mix/02.flac"

	var mu sync.Mutex
	filemetasCalls := 0
	linkGen := 1
	installProviderTransport(t, transportFunc(func(req *http.Request) (*http.Response, error) {
		key := req.URL.Host + req.URL.Path
		switch key {
		case "pan.baidu.com/rest/2.0/xpan/nas":
			return providerResponse(req, 200, "application/json", `{"errno":0,"vip_type":2}`), nil
		case "pan.baidu.com/rest/2.0/xpan/multimedia":
			method := req.URL.Query().Get("method")
			if method == "listall" {
				body, _ := json.Marshal(map[string]any{
					"errno":    0,
					"has_more": 0,
					"list": []map[string]any{
						{"fs_id": 3001, "server_filename": "01.flac", "path": dir + "/01.flac", "size": 4, "isdir": 0},
						{"fs_id": 3002, "server_filename": "02.flac", "path": dir + "/02.flac", "size": 4, "isdir": 0},
					},
				})
				return providerResponse(req, 200, "application/json", string(body)), nil
			}
			mu.Lock()
			filemetasCalls++
			call := filemetasCalls
			mu.Unlock()
			fsids := req.URL.Query().Get("fsids")
			if call == 1 {
				if fsids != "[3001,3002]" {
					t.Fatalf("expected batched fsids [3001,3002], got %s", fsids)
				}
				return providerResponse(req, 200, "application/json", `{"errno":0,"list":[{"fs_id":3001,"dlink":"https://d.pcs.baidu.com/file/3001-1"},{"fs_id":3002,"dlink":"https://d.pcs.baidu.com/file/3002-1"}]}`), nil
			}
			linkGen++
			if fsids != "[3001]" {
				t.Fatalf("expected renewal fsids [3001], got %s", fsids)
			}
			return providerResponse(req, 200, "application/json", `{"errno":0,"list":[{"fs_id":3001,"dlink":"https://d.pcs.baidu.com/file/3001-2"}]}`), nil
		case "d.pcs.baidu.com/file/3001-1":
			return providerResponse(req, 403, "text/plain", "expired"), nil
		case "d.pcs.baidu.com/file/3001-2":
			reply := providerResponse(req, 206, "application/octet-stream", "WXYZ")
			reply.Header.Set("Content-Range", "bytes 0-3/4")
			reply.Header.Set("ETag", `"v1"`)
			return reply, nil
		case "d.pcs.baidu.com/file/3002-1":
			reply := providerResponse(req, 206, "application/octet-stream", "ABCD")
			reply.Header.Set("Content-Range", "bytes 0-3/4")
			reply.Header.Set("ETag", `"v2"`)
			return reply, nil
		default:
			t.Fatalf("unexpected request URL: %s", req.URL.String())
			return nil, nil
		}
	}))

	h, status := openStorage(initConfig{
		Driver:  "BaiduNetdisk",
		Root:    "/",
		MountID: "fixture-prewarm",
		Addition: json.RawMessage(`{"auth_source":"openlist","refresh_token":"r","access_token":"a","download_api":"official"}`),
	})
	if status != 0 {
		t.Fatalf("openStorage status=%d", status)
	}
	defer h.release()

	pager := h.drv.(baiduTreePager)
	if _, _, err := pager.ListTreePage(t.Context(), "/", 0); err != nil {
		t.Fatalf("ListTreePage failed: %v", err)
	}

	prewarmed, err := prewarmStorageLinks(t.Context(), h, []string{"/" + rel1, rel2})
	if err != nil || prewarmed != 2 {
		t.Fatalf("prewarmStorageLinks failed: prewarmed=%d err=%v", prewarmed, err)
	}

	// Both openFileLink calls must hit linkCache without issuing extra filemetas calls.
	link2, sz2, ver2, err := h.openFileLink(t.Context(), rel2)
	if err != nil || sz2 != 4 || !strings.HasPrefix(link2.URL, "https://d.pcs.baidu.com/file/3002-1") {
		t.Fatalf("openFileLink(02) failed: link=%v sz=%d err=%v", link2, sz2, err)
	}
	r2 := rangeFile{mount: h, link: link2, size: sz2, rel: rel2, version: ver2}
	var buf2 [4]byte
	if err := r2.read(t.Context(), 0, buf2[:]); err != nil || string(buf2[:]) != "ABCD" {
		_ = r2.link.Close()
		t.Fatalf("range read(02) failed: %q %v", buf2, err)
	}
	_ = r2.link.Close()

	link1, sz1, ver1, err := h.openFileLink(t.Context(), rel1)
	if err != nil || sz1 != 4 || !strings.HasPrefix(link1.URL, "https://d.pcs.baidu.com/file/3001-1") {
		t.Fatalf("openFileLink(01) failed: link=%v sz=%d err=%v", link1, sz1, err)
	}
	r1 := rangeFile{mount: h, link: link1, size: sz1, rel: rel1, version: ver1}
	var buf1 [4]byte
	if err := r1.read(t.Context(), 0, buf1[:]); err != nil || string(buf1[:]) != "WXYZ" {
		_ = r1.link.Close()
		t.Fatalf("range read(01) with 403 invalidation + renewal failed: %q %v", buf1, err)
	}
	_ = r1.link.Close()

	mu.Lock()
	defer mu.Unlock()
	if filemetasCalls != 2 || linkGen != 2 {
		t.Fatalf("expected 1 batched prewarm + 1 renewal filemetas call, got calls=%d gen=%d", filemetasCalls, linkGen)
	}
}
