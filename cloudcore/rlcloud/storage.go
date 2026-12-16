package main

import (
	"context"
	"crypto/sha256"
	"encoding/hex"
	"encoding/json"
	"errors"
	"net/url"
	"os"
	"path"
	"path/filepath"
	"runtime"
	"strings"
	"time"

	"github.com/OpenListTeam/OpenList/v4/internal/driver"
	"github.com/OpenListTeam/OpenList/v4/internal/model"
	"github.com/OpenListTeam/OpenList/v4/internal/stream"
	"github.com/OpenListTeam/OpenList/v4/pkg/utils"
	"github.com/google/uuid"
)

const sourceScheme = "rlcloud://"

func newStorage(d driver.Driver, cfg initConfig) (*storageHandle, error) {
	root := storageRoot(d, cfg.Root)
	h := &storageHandle{drv: d, root: root, dataDir: cfg.DataDir, refs: 1}
	if cfg.Driver == "Local" {
		r, err := os.OpenRoot(root)
		if err != nil {
			return nil, err
		}
		h.local = r
		h.syncRoot = cfg.MountID != ""
	}
	h.sourceID = storageSourceID(d, cfg, root)
	return h, nil
}

func storageRoot(d driver.Driver, root string) string {
	if _, ok := d.(*aliStock); ok {
		return "/"
	}
	if openList, ok := d.(*openListRead); ok {
		return openList.GetRootPath()
	}
	if root == "" {
		switch a := d.(type) {
		case driver.IRootId:
			root = a.GetRootId()
		case driver.IRootPath:
			root = a.GetRootPath()
		}
	}
	return root
}

func storageSourceID(d driver.Driver, cfg initConfig, root string) string {
	// Only non-secret mount attributes participate in the persistent queue identity.
	var fields map[string]json.RawMessage
	_ = json.Unmarshal(cfg.Addition, &fields)
	identity := []string{cfg.Driver, filepath.ToSlash(root)}
	if stock, ok := d.(*aliStock); ok {
		identity[1] = stock.GetRootId()
	}
	if openList, ok := d.(*openListRead); ok {
		identity = append(identity, cfg.MountID, openList.addition.Address, openList.addition.Vendor, openList.addition.Username)
	} else if _, commercial := providers[cfg.Driver]; commercial {
		identityID := cfg.MountID
		if identityID == "" {
			// Legacy direct mounts can still browse, but must not share a cache
			// or queue identity with another account on the same provider.
			identityID = uuid.NewString()
		}
		identity = append(identity, identityID)
		var scope map[string]string
		raw, err := json.Marshal(d.GetAddition())
		if err == nil {
			_ = json.Unmarshal(raw, &scope)
		}
		identity = append(identity, scope["drive_type"], scope["tenant"], scope["region"])
	} else {
		if cfg.Driver == "Local" && cfg.MountID != "" {
			identity = append(identity, cfg.MountID)
		}
		for _, key := range []string{"address", "username", "endpoint", "bucket", "region"} {
			var value string
			_ = json.Unmarshal(fields[key], &value)
			identity = append(identity, value)
		}
	}
	b, _ := json.Marshal(identity)
	sum := sha256.Sum256(b)
	return hex.EncodeToString(sum[:16])
}

// The UI always uses mount-relative paths. A saved queue entry also identifies its mount.
func (h *storageHandle) relative(p string) (string, error) {
	if strings.HasPrefix(p, sourceScheme) {
		var ok bool
		p, ok = strings.CutPrefix(p, sourceScheme+h.sourceID+"/")
		if !ok {
			return "", errors.New("曲目所属网盘与当前挂载不同")
		}
	}
	p = strings.ReplaceAll(p, "\\", "/")
	if strings.HasPrefix(p, "//") || strings.ContainsAny(p, "\x00\r\n") {
		return "", errors.New("网盘路径无效")
	}
	for _, segment := range strings.Split(p, "/") {
		if segment == ".." || (h.local != nil && strings.Contains(segment, ":")) {
			return "", errors.New("网盘路径超出挂载目录")
		}
	}
	return strings.TrimPrefix(path.Clean("/"+p), "/"), nil
}

func (h *storageHandle) rootObject(ctx context.Context) (model.Obj, error) {
	if g, ok := h.drv.(driver.GetRooter); ok {
		return g.GetRoot(ctx)
	}
	return &model.Object{ID: h.root, Path: h.root, Name: "/", IsFolder: true}, nil
}

// Path drivers can look up an object directly. For ID drivers keep the concrete
// objects returned by List: their IDs and driver-specific fields cannot be invented from names.
func (h *storageHandle) object(ctx context.Context, rel string) (model.Obj, error) {
	if h.local != nil {
		name := filepath.FromSlash(rel)
		if name == "" {
			name = "."
		}
		st, err := h.local.Stat(name)
		if err != nil {
			return nil, err
		}
		return &model.Object{Path: filepath.Join(h.root, name), Name: st.Name(), Size: st.Size(), Modified: st.ModTime(), IsFolder: st.IsDir()}, nil
	}
	if rel == "" {
		return h.rootObject(ctx)
	}
	if r, ok := h.drv.(driver.IRootPath); ok && r.GetRootPath() == h.root {
		if getter, ok := h.drv.(driver.Getter); ok {
			return getter.Get(ctx, "/"+rel)
		}
	}
	parent, err := h.rootObject(ctx)
	if err != nil {
		return nil, err
	}
	dir := "/"
	for _, component := range strings.Split(rel, "/") {
		if !parent.IsDir() {
			return nil, errors.New("上级路径不是目录")
		}
		children, err := h.drv.List(ctx, parent, model.ListArgs{ReqPath: dir})
		if err != nil {
			return nil, err
		}
		parent = nil
		for _, child := range children {
			if child.GetName() == component {
				if parent != nil {
					return nil, errors.New("网盘中有多个同名条目")
				}
				parent = child
			}
		}
		if parent == nil {
			return nil, os.ErrNotExist
		}
		dir = path.Join(dir, component)
	}
	return parent, nil
}

// A registered sync root is a read-only filesystem bridge. Keep directory
// enumeration on the same os.Root boundary used for opening file data.
func (h *storageHandle) listSyncRoot(rel string) ([]model.Obj, error) {
	name := filepath.FromSlash(rel)
	if name == "" {
		name = "."
	}
	folder, err := h.local.Open(name)
	if err != nil {
		return nil, err
	}
	defer folder.Close()
	entries, err := folder.ReadDir(-1)
	if err != nil {
		return nil, err
	}
	items := make([]model.Obj, 0, len(entries))
	for _, entry := range entries {
		if strings.HasPrefix(entry.Name(), ".") || strings.Contains(entry.Name(), ":") {
			continue
		}
		info, err := h.local.Lstat(filepath.Join(name, entry.Name()))
		if err != nil {
			continue
		}
		mode := info.Mode() & os.ModeType
		// Windows reports Cloud Files placeholders as ModeIrregular. Opening
		// a non-regular item still requires the actual cloud reparse tag.
		if !info.IsDir() && !info.Mode().IsRegular() && !(runtime.GOOS == "windows" && mode == os.ModeIrregular) {
			continue
		}
		items = append(items, &model.Object{Name: entry.Name(), Size: info.Size(),
			Modified: info.ModTime(), IsFolder: info.IsDir()})
	}
	return items, nil
}

func (h *storageHandle) fileLink(ctx context.Context, rel string) (*model.Link, int64, error) {
	link, size, _, err := h.openFileLink(ctx, rel)
	return link, size, err
}

type objectVersion struct{ id, modified, checksums string }

type concurrentPathLinker interface {
	GetPathObj(ctx context.Context, fullPath string) (model.Obj, error)
	InvalidatePathObj(targetPath string)
	ConcurrentReadSafe() bool
}

type linkPrewarmer interface {
	PrewarmLinks(ctx context.Context, paths []string) error
	InvalidatePathLink(ctx context.Context, targetPath string)
}

func (h *storageHandle) invalidateCachedLink(ctx context.Context, rel string) {
	if h == nil || rel == "" {
		return
	}
	if lp, ok := h.drv.(linkPrewarmer); ok {
		lp.InvalidatePathLink(ctx, path.Join("/", h.root, rel))
	}
}

func (h *storageHandle) openFileLink(ctx context.Context, rel string) (*model.Link, int64, objectVersion, error) {
	cpl, fastConcurrent := h.drv.(concurrentPathLinker)
	useConcurrentFastPath := h.local == nil && fastConcurrent && cpl.ConcurrentReadSafe()
	if !useConcurrentFastPath {
		h.driverMu.Lock()
		defer h.driverMu.Unlock()
	}
	if h.local != nil {
		f, err := h.local.Open(filepath.FromSlash(rel))
		if err != nil {
			return nil, 0, objectVersion{}, err
		}
		st, err := f.Stat()
		if err != nil || (!st.Mode().IsRegular() && !(h.syncRoot && isSyncPlaceholder(f))) {
			f.Close()
			return nil, 0, objectVersion{}, errors.New("所选条目不是可读文件")
		}
		size := st.Size()
		link := &model.Link{ContentLength: size, RangeReader: stream.GetRangeReaderFromMFile(size, f)}
		link.SyncClosers.Add(f)
		return link, size, objectVersion{}, nil
	}
	var obj model.Obj
	var err error
	fastFullPath := path.Join("/", h.root, rel)
	if useConcurrentFastPath {
		if rel == "" {
			obj, err = h.rootObject(ctx)
		} else {
			obj, err = cpl.GetPathObj(ctx, fastFullPath)
		}
	} else {
		obj, err = h.object(ctx, rel)
	}
	if err != nil {
		return nil, 0, objectVersion{}, err
	}
	if obj.IsDir() {
		return nil, 0, objectVersion{}, errors.New("所选条目是目录")
	}
	link, err := h.drv.Link(ctx, obj, model.LinkArgs{})
	if err != nil && useConcurrentFastPath && rel != "" {
		cpl.InvalidatePathObj(fastFullPath)
	}
	if err != nil {
		return nil, 0, objectVersion{}, err
	}
	if link == nil {
		return nil, 0, objectVersion{}, errors.New("驱动没有返回文件链接")
	}
	if _, commercial := providers[h.drv.Config().Name]; commercial && link.URL != "" {
		u, err := url.Parse(link.URL)
		openList, isOpenList := h.drv.(*openListRead)
		if err != nil || u.Host == "" || u.User != nil ||
			(u.Scheme != "https" && !(isOpenList && openList.localDownload(u))) {
			link.Close()
			return nil, 0, objectVersion{}, errors.New("网盘未提供安全的下载地址")
		}
	}
	size := obj.GetSize()
	if link.ContentLength > 0 {
		size = link.ContentLength
	}
	hash := obj.GetHash()
	version := objectVersion{obj.GetID(), obj.ModTime().UTC().Format(time.RFC3339Nano),
		strings.ToLower(hash.GetHash(utils.SHA256) + ":" + hash.GetHash(utils.SHA1) + ":" + hash.GetHash(utils.MD5))}
	return link, size, version, nil
}
