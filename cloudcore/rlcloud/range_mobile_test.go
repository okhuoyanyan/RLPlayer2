package main

import (
	"bytes"
	"context"
	"fmt"
	"net/http"
	"net/http/httptest"
	"sync"
	"sync/atomic"
	"testing"

	"github.com/OpenListTeam/OpenList/v4/internal/model"
)

func TestMobileRangeWindowContinuesAndSeeks(t *testing.T) {
	data := make([]byte, mobileWindowBytes*2+17)
	for i := range data {
		data[i] = byte(i ^ (i >> 7) ^ (i >> 13))
	}
	var requests []string
	var mu sync.Mutex
	server := httptest.NewServer(http.HandlerFunc(func(w http.ResponseWriter, req *http.Request) {
		var first, last int
		value := req.Header.Get("Range")
		if _, err := fmt.Sscanf(value, "bytes=%d-%d", &first, &last); err != nil ||
			first < 0 || last >= len(data) || last < first || last-first+1 > mobileWindowBytes {
			w.WriteHeader(http.StatusRequestedRangeNotSatisfiable)
			return
		}
		mu.Lock()
		requests = append(requests, value)
		mu.Unlock()
		w.Header().Set("Content-Range", fmt.Sprintf("bytes %d-%d/%d", first, last, len(data)))
		w.Header().Set("Content-Length", fmt.Sprint(last-first+1))
		w.Header().Set("ETag", "\"fixture-v1\"")
		w.WriteHeader(http.StatusPartialContent)
		w.Write(data[first : last+1])
	}))
	defer server.Close()
	file := rangeFile{link: &model.Link{URL: server.URL}, size: int64(len(data))}
	defer file.closeWindow()
	read := func(offset, length int) {
		t.Helper()
		result := make([]byte, length)
		if err := file.readWith(context.Background(), int64(offset), result, file.readMobileOnce); err != nil {
			t.Fatal(err)
		}
		if !bytes.Equal(result, data[offset:offset+length]) {
			t.Fatalf("Wrong bytes at offset %d", offset)
		}
	}
	read(0, 256)
	read(256, 512)
	read(4096, 32)
	read(4128, 40)
	read(mobileWindowBytes*2+10, 7)
	if file.mobile != nil {
		t.Fatal("Completed upstream window is still held")
	}
	mu.Lock()
	defer mu.Unlock()
	want := []string{
		fmt.Sprintf("bytes=0-%d", mobileWindowBytes-1),
		fmt.Sprintf("bytes=4096-%d", 4096+mobileWindowBytes-1),
		fmt.Sprintf("bytes=%d-%d", len(data)-7, len(data)-1),
	}
	if fmt.Sprint(requests) != fmt.Sprint(want) {
		t.Fatalf("Received %v; expected %v", requests, want)
	}
}

func TestMobileRangeWindowFallsBackWhenServerLimitsRanges(t *testing.T) {
	const size = 12
	server := httptest.NewServer(http.HandlerFunc(func(w http.ResponseWriter, req *http.Request) {
		if req.Header.Get("Range") != "bytes=0-3" {
			w.WriteHeader(http.StatusRequestedRangeNotSatisfiable)
			return
		}
		w.Header().Set("Content-Range", "bytes 0-3/12")
		w.WriteHeader(http.StatusPartialContent)
		w.Write([]byte("data"))
	}))
	defer server.Close()
	file := rangeFile{link: &model.Link{URL: server.URL}, size: size}
	defer file.closeWindow()
	output := make([]byte, 4)
	if err := file.readWith(context.Background(), 0, output, file.readMobileOnce); err != nil || string(output) != "data" {
		t.Fatalf("Exact range fallback failed: %v", err)
	}
}

func TestMobileRangeWindowRecoversFromTruncatedBody(t *testing.T) {
	const data = "0123456789abcdefghijklmnopqrstuv"
	var requests atomic.Int32
	server := httptest.NewServer(http.HandlerFunc(func(w http.ResponseWriter, req *http.Request) {
		var rangeHeader, contentRange, body string
		var length int
		switch requests.Add(1) {
		case 1:
			rangeHeader, contentRange, body, length = "bytes=0-31", "bytes 0-31/32", data[:6], 32
		case 2:
			rangeHeader, contentRange, body, length = "bytes=4-7", "bytes 4-7/32", data[4:8], 4
		default:
			t.Error("unexpected additional request")
			w.WriteHeader(http.StatusBadRequest)
			return
		}
		if req.Header.Get("Range") != rangeHeader {
			t.Errorf("Range = %q, want %q", req.Header.Get("Range"), rangeHeader)
		}
		w.Header().Set("Content-Range", contentRange)
		w.Header().Set("Content-Length", fmt.Sprint(length))
		w.WriteHeader(http.StatusPartialContent)
		_, _ = w.Write([]byte(body))
	}))
	defer server.Close()
	file := rangeFile{link: &model.Link{URL: server.URL}, size: int64(len(data))}
	defer file.closeWindow()
	for _, offset := range []int64{0, 4} {
		output := make([]byte, 4)
		if err := file.readWith(t.Context(), offset, output, file.readMobileOnce); err != nil || string(output) != data[offset:offset+4] {
			t.Fatalf("read at %d: %q, %v", offset, output, err)
		}
	}
	if n := requests.Load(); n != 2 {
		t.Fatalf("got %d requests, want one window and one retry", n)
	}
}
