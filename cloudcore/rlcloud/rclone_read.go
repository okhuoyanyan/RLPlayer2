package main

import (
	"context"
	"errors"
	"io"
	"log/slog"
	"os"
	"path"
	"strings"
	"sync"

	"github.com/OpenListTeam/OpenList/v4/internal/driver"
	"github.com/OpenListTeam/OpenList/v4/internal/model"
	"github.com/OpenListTeam/OpenList/v4/internal/op"
	"github.com/OpenListTeam/OpenList/v4/pkg/http_range"
	_ "github.com/rclone/rclone/backend/drive"
	_ "github.com/rclone/rclone/backend/onedrive"
	rc "github.com/rclone/rclone/fs"
)

const (
	rcloneGoogleName   = "RcloneGoogleDrive"
	rcloneOneDriveName = "RcloneOneDrive"
)

var rcloneGoogleConfigMu sync.Mutex

type rcloneRead struct {
	model.Storage
	name, backend string
	addition      rcloneAddition
	settings      *rcloneSettings
	files         rc.Fs
}

type rcloneAddition struct {
	driver.RootPath
	Token     string `json:"token"`
	DriveID   string `json:"drive_id"`
	DriveType string `json:"drive_type"`
}

// rclone's refresh client writes through a private per-mount config map.
// It is intentionally independent of the rclone CLI configuration and environment.
type rcloneSettings struct {
	mu sync.RWMutex
	m  map[string]string
}

func (m *rcloneSettings) Get(key string) (string, bool) {
	m.mu.RLock()
	defer m.mu.RUnlock()
	value, ok := m.m[key]
	return value, ok
}
func (m *rcloneSettings) Set(key, value string) {
	m.mu.Lock()
	defer m.mu.Unlock()
	m.m[key] = value
}

func rcloneOptions(backend string) (*rc.RegInfo, *rcloneSettings, error) {
	info, err := rc.Find(backend)
	if err != nil {
		return nil, nil, err
	}
	settings := &rcloneSettings{m: make(map[string]string)}
	for _, option := range info.Options {
		settings.Set(option.Name, option.String())
	}
	if backend == "drive" {
		settings.Set("scope", "drive.readonly")
		settings.Set("skip_gdocs", "true")
	} else {
		settings.Set("access_scopes", "Files.Read offline_access")
	}
	return info, settings, nil
}

func init() {
	// The desktop host reports sanitized errors. The upstream logger may include
	// HTTP response bodies or signed download URLs and is private to this DLL.
	rc.SetLogger(slog.NewTextHandler(io.Discard, nil))
	op.RegisterDriver(func() driver.Driver { return &rcloneRead{name: rcloneGoogleName, backend: "drive"} })
	op.RegisterDriver(func() driver.Driver { return &rcloneRead{name: rcloneOneDriveName, backend: "onedrive"} })
}

func (d *rcloneRead) Config() driver.Config { return driver.Config{Name: d.name, DefaultRoot: "/"} }
func (d *rcloneRead) GetAddition() driver.Additional {
	if d.settings != nil {
		d.addition.Token, _ = d.settings.Get("token")
	}
	return &d.addition
}
func (d *rcloneRead) GetRootPath() string { return d.addition.RootFolderPath }
func (d *rcloneRead) GetRoot(context.Context) (model.Obj, error) {
	return &model.Object{Name: "/", IsFolder: true}, nil
}
func (d *rcloneRead) Drop(ctx context.Context) error {
	if close, ok := d.files.(rc.Shutdowner); ok {
		return close.Shutdown(ctx)
	}
	return nil
}
func (d *rcloneRead) Init(ctx context.Context) error {
	if os.Getenv("RTA_NET_TESTS") == "0" {
		return errors.New("测试模式不连接官方网盘")
	}
	info, settings, err := rcloneOptions(d.backend)
	if err != nil {
		return err
	}
	settings.Set("token", d.addition.Token)
	if d.backend == "onedrive" {
		settings.Set("drive_id", d.addition.DriveID)
		settings.Set("drive_type", d.addition.DriveType)
	}
	ctx, config := rc.AddConfig(ctx)
	config.LogLevel = rc.LogLevelEmergency
	config.LowLevelRetries = 2
	if d.backend == "drive" {
		rcloneGoogleConfigMu.Lock()
		defer rcloneGoogleConfigMu.Unlock()
	}
	d.files, err = info.NewFs(ctx, "rlplayer-"+d.backend, strings.Trim(d.GetRootPath(), "/"), settings)
	if err == nil {
		d.settings = settings
	}
	return err
}

type rcloneFile struct {
	model.Object
	file rc.Object
}

func (d *rcloneRead) List(ctx context.Context, dir model.Obj, _ model.ListArgs) ([]model.Obj, error) {
	entries, err := d.files.List(ctx, strings.TrimPrefix(dir.GetPath(), "/"))
	if err != nil {
		return nil, errors.New("无法列出 rclone 网盘目录")
	}
	result := make([]model.Obj, 0, len(entries))
	for _, entry := range entries {
		remote := entry.Remote()
		name := path.Base(remote)
		if name == "." || name == ".." || strings.ContainsAny(name, "\\\x00\r\n") {
			continue
		}
		id := remote
		if ident, ok := entry.(rc.IDer); ok {
			id = ident.ID()
		}
		obj := model.Object{ID: id, Path: remote, Name: name, Size: entry.Size(), Modified: entry.ModTime(ctx)}
		if f, ok := entry.(rc.Object); ok {
			result = append(result, &rcloneFile{Object: obj, file: f})
		} else if _, ok := entry.(rc.Directory); ok {
			obj.IsFolder = true
			result = append(result, &obj)
		}
	}
	return result, nil
}

// The reader retains the actual rclone object, so CDN redirects and refreshed
// tokens are handled inside the matching upstream backend.
type rcloneRangeReader struct{ file rc.Object }

func (r rcloneRangeReader) RangeRead(ctx context.Context, span http_range.Range) (io.ReadCloser, error) {
	size := r.file.Size()
	if size >= 0 && (span.Start < 0 || span.Length < 0 || span.Start > size-span.Length) {
		return nil, errors.New("网盘读取区间无效")
	}
	if span.Start == 0 && span.Length == size {
		return r.file.Open(ctx)
	}
	return r.file.Open(ctx, &rc.RangeOption{Start: span.Start, End: span.Start + span.Length - 1})
}

func (d *rcloneRead) Link(_ context.Context, file model.Obj, _ model.LinkArgs) (*model.Link, error) {
	entry, ok := file.(*rcloneFile)
	if !ok {
		return nil, errors.New("rclone 网盘文件对象无效")
	}
	return &model.Link{ContentLength: file.GetSize(), RangeReader: rcloneRangeReader{entry.file}}, nil
}
