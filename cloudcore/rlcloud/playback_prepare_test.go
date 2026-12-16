package main

import (
	"bytes"
	"context"
	"encoding/binary"
	"encoding/json"
	"net/http"
	"net/http/httptest"
	"testing"
	"time"
)

func TestPlaybackPreparationMatchesDSFBitRate(t *testing.T) {
	for _, tc := range []struct {
		name string
		rate uint32
		mode string
	}{
		{"DSD64", 2_822_400, "range"},
		{"DSD128", 5_644_800, "cache"},
		{"invalid-rate", 0, "cache"},
	} {
		t.Run(tc.name, func(t *testing.T) {
			const track = "sample.dsf"
			const payloadBytes = 2 << 20
			data := bytes.Repeat([]byte{0x69}, 92+payloadBytes)
			clear(data[:92])
			copy(data[0:], "DSD ")
			copy(data[28:], "fmt ")
			copy(data[80:], "data")
			binary.LittleEndian.PutUint64(data[4:], 28)
			binary.LittleEndian.PutUint64(data[12:], uint64(len(data)))
			binary.LittleEndian.PutUint64(data[32:], 52)
			binary.LittleEndian.PutUint32(data[40:], 1)
			binary.LittleEndian.PutUint32(data[48:], 2)
			binary.LittleEndian.PutUint32(data[52:], 2)
			binary.LittleEndian.PutUint32(data[56:], tc.rate)
			binary.LittleEndian.PutUint32(data[60:], 1)
			binary.LittleEndian.PutUint64(data[64:], payloadBytes*4)
			binary.LittleEndian.PutUint32(data[72:], 4096)
			binary.LittleEndian.PutUint64(data[84:], payloadBytes+12)

			server := httptest.NewServer(http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
				switch r.URL.Path {
				case "/api/fs/list":
					_ = json.NewEncoder(w).Encode(map[string]any{"code": 200, "data": openListPage{}})
				case "/api/fs/get":
					_ = json.NewEncoder(w).Encode(map[string]any{"code": 200, "data": openListObject{
						Name: track, Size: int64(len(data)), RawURL: "/download",
					}})
				case "/download":
					if r.Header.Get("Range") == "bytes=262144-1310719" {
						// One MiB in 1.05 seconds, about 1 MB/s.
						select {
						case <-r.Context().Done():
							return
						case <-time.After(1050 * time.Millisecond):
						}
					}
					http.ServeContent(w, r, track, time.Time{}, bytes.NewReader(data))
				default:
					w.WriteHeader(http.StatusNotFound)
				}
			}))
			defer server.Close()
			config, _ := json.Marshal(map[string]string{
				"url": server.URL, "vendor": "baidu", "token": "fixture-token",
			})
			h, status := openStorage(initConfig{Driver: openListReadName, Root: "/", MountID: tc.name, DataDir: t.TempDir(), Addition: config})
			if status != 0 {
				t.Fatalf("openStorage: %d", status)
			}
			ctx, cancel := context.WithCancel(t.Context())
			defer cancel()
			transfer := &preparationTransfer{ctx: ctx, cancel: cancel, state: "running"}
			preparations.lanes <- struct{}{}
			transfer.run(h, track, false)
			if transfer.state != "ready" || transfer.result["mode"] != tc.mode {
				t.Fatalf("state = %s, result = %#v, want ready/%s", transfer.state, transfer.result, tc.mode)
			}
		})
	}
}
