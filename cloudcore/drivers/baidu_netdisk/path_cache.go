package baidu_netdisk

import (
	"context"
	"os"
	stdpath "path"
	"strings"
	"sync"
	"time"

	"github.com/OpenListTeam/OpenList/v4/internal/model"
)

const (
	baiduObjCacheTTL     = 30 * time.Minute
	baiduObjCacheMaxSize = 100000
	baiduLinkCacheTTL    = 10 * time.Minute
)

type cachedBaiduObj struct {
	obj       model.Obj
	expiresAt time.Time
}

type pathObjCache struct {
	mu    sync.Mutex
	items map[string]cachedBaiduObj
}

var baiduPathCaches sync.Map // map[*BaiduNetdisk]*pathObjCache

type cachedBaiduLink struct {
	dlink     string
	expiresAt time.Time
}

type officialLinkCache struct {
	mu    sync.Mutex
	items map[string]cachedBaiduLink
}

var baiduLinkCaches sync.Map // map[*BaiduNetdisk]*officialLinkCache

func (d *BaiduNetdisk) linkCache() *officialLinkCache {
	if existing, ok := baiduLinkCaches.Load(d); ok {
		return existing.(*officialLinkCache)
	}
	fresh := &officialLinkCache{items: make(map[string]cachedBaiduLink)}
	actual, _ := baiduLinkCaches.LoadOrStore(d, fresh)
	return actual.(*officialLinkCache)
}

func (c *officialLinkCache) lookup(fsid string, now time.Time) (string, bool) {
	if fsid == "" {
		return "", false
	}
	c.mu.Lock()
	defer c.mu.Unlock()
	entry, ok := c.items[fsid]
	if !ok {
		return "", false
	}
	if now.After(entry.expiresAt) {
		delete(c.items, fsid)
		return "", false
	}
	return entry.dlink, true
}

func (c *officialLinkCache) store(fsid, dlink string, now time.Time) {
	if fsid == "" || dlink == "" {
		return
	}
	c.mu.Lock()
	defer c.mu.Unlock()
	if len(c.items) >= baiduObjCacheMaxSize {
		for k, v := range c.items {
			if now.After(v.expiresAt) {
				delete(c.items, k)
			}
		}
		if len(c.items) >= baiduObjCacheMaxSize {
			target := (baiduObjCacheMaxSize * 3) / 4
			for k := range c.items {
				if len(c.items) <= target {
					break
				}
				delete(c.items, k)
			}
		}
	}
	c.items[fsid] = cachedBaiduLink{dlink: dlink, expiresAt: now.Add(baiduLinkCacheTTL)}
}

func (c *officialLinkCache) invalidate(fsid string) {
	if fsid == "" {
		return
	}
	c.mu.Lock()
	defer c.mu.Unlock()
	delete(c.items, fsid)
}

func (d *BaiduNetdisk) objCache() *pathObjCache {
	if existing, ok := baiduPathCaches.Load(d); ok {
		return existing.(*pathObjCache)
	}
	fresh := &pathObjCache{items: make(map[string]cachedBaiduObj)}
	actual, _ := baiduPathCaches.LoadOrStore(d, fresh)
	return actual.(*pathObjCache)
}

func normalizeBaiduCachePath(p string) string {
	p = strings.ReplaceAll(p, "\\", "/")
	if p == "" {
		return "/"
	}
	if !strings.HasPrefix(p, "/") {
		p = "/" + p
	}
	return stdpath.Clean(p)
}

func (c *pathObjCache) lookup(cleanPath string, now time.Time) (model.Obj, bool) {
	c.mu.Lock()
	defer c.mu.Unlock()
	entry, ok := c.items[cleanPath]
	if !ok {
		return nil, false
	}
	if now.After(entry.expiresAt) {
		delete(c.items, cleanPath)
		return nil, false
	}
	return entry.obj, true
}

func (c *pathObjCache) trimLocked(incoming int, now time.Time) {
	if len(c.items)+incoming <= baiduObjCacheMaxSize {
		return
	}
	for k, v := range c.items {
		if now.After(v.expiresAt) {
			delete(c.items, k)
		}
	}
	if len(c.items)+incoming <= baiduObjCacheMaxSize {
		return
	}
	// Evict oldest ~25% of entries rather than flushing the whole cache.
	target := max(0, (baiduObjCacheMaxSize*3)/4-incoming)
	for k := range c.items {
		if len(c.items) <= target {
			break
		}
		delete(c.items, k)
	}
}

func (c *pathObjCache) storeBatch(parentDir string, files []File, now time.Time) {
	c.mu.Lock()
	defer c.mu.Unlock()
	c.trimLocked(len(files), now)
	exp := now.Add(baiduObjCacheTTL)
	for _, f := range files {
		obj := fileToObj(f)
		fp := f.Path
		if fp == "" {
			fp = stdpath.Join(parentDir, obj.GetName())
		}
		clean := normalizeBaiduCachePath(fp)
		c.items[clean] = cachedBaiduObj{obj: obj, expiresAt: exp}
	}
}

func (c *pathObjCache) storeTreeBatch(files []File, now time.Time) {
	if len(files) == 0 {
		return
	}
	c.mu.Lock()
	defer c.mu.Unlock()
	c.trimLocked(len(files), now)
	exp := now.Add(baiduObjCacheTTL)
	for _, f := range files {
		if f.Path == "" {
			continue
		}
		clean := normalizeBaiduCachePath(f.Path)
		c.items[clean] = cachedBaiduObj{obj: fileToObj(f), expiresAt: exp}
	}
}

func (c *pathObjCache) invalidate(cleanPath string) {
	c.mu.Lock()
	defer c.mu.Unlock()
	delete(c.items, cleanPath)
}

func (d *BaiduNetdisk) ConcurrentReadSafe() bool {
	return true
}

func (d *BaiduNetdisk) GetPathObj(ctx context.Context, targetPath string) (model.Obj, error) {
	clean := normalizeBaiduCachePath(targetPath)
	if clean == "/" {
		return &model.Object{ID: "/", Path: "/", Name: "/", IsFolder: true}, nil
	}
	cache := d.objCache()
	now := time.Now()
	if obj, ok := cache.lookup(clean, now); ok {
		return obj, nil
	}
	parentDir := stdpath.Dir(clean)
	files, err := d.getFiles(ctx, parentDir)
	if err != nil {
		return nil, err
	}
	now = time.Now()
	cache.storeBatch(parentDir, files, now)
	if obj, ok := cache.lookup(clean, now); ok {
		return obj, nil
	}
	// Fallback match by filename inside the listed parent directory
	base := stdpath.Base(clean)
	for _, f := range files {
		obj := fileToObj(f)
		if obj.GetName() == base {
			return obj, nil
		}
	}
	return nil, os.ErrNotExist
}

func (d *BaiduNetdisk) InvalidatePathObj(targetPath string) {
	clean := normalizeBaiduCachePath(targetPath)
	if obj, ok := d.objCache().lookup(clean, time.Now()); ok && obj.GetID() != "" {
		d.linkCache().invalidate(obj.GetID())
	}
	d.objCache().invalidate(clean)
}

func (d *BaiduNetdisk) InvalidatePathLink(ctx context.Context, targetPath string) {
	clean := normalizeBaiduCachePath(targetPath)
	if obj, ok := d.objCache().lookup(clean, time.Now()); ok && obj.GetID() != "" {
		d.linkCache().invalidate(obj.GetID())
	}
}
