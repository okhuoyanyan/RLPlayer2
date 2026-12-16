// SPDX-License-Identifier: AGPL-3.0-or-later
package baidu_netdisk

import (
	"context"
	"encoding/json"
	"net/http"
	"path"
	"strconv"
	"strings"
	"time"
	"unicode/utf8"

	"github.com/OpenListTeam/OpenList/v4/drivers/base"
	"github.com/OpenListTeam/OpenList/v4/internal/errs"
	"github.com/OpenListTeam/OpenList/v4/internal/model"
)

func (d *BaiduNetdisk) deferScan(retryAfter string) {
	now := time.Now()
	until := now.Add(2 * time.Second)
	if seconds, err := strconv.ParseInt(retryAfter, 10, 64); err == nil && seconds >= 0 {
		// Cap the representation, not the delay normally supplied by Baidu.
		until = now.Add(time.Duration(min(seconds, int64((365*24*time.Hour)/time.Second))) * time.Second)
	} else if date, err := http.ParseTime(retryAfter); err == nil && date.After(now) {
		until = date
	}
	next := until.Unix() + 1 // Round up so a retry never starts before the advertised second.
	for current := d.scanLimitedUntil.Load(); next > current; current = d.scanLimitedUntil.Load() {
		if d.scanLimitedUntil.CompareAndSwap(current, next) {
			break
		}
	}
}

// ListTreePage reads the documented ListAll endpoint with the already valid
// grant. A refusal of this additional API alone must not rotate credentials.
func (d *BaiduNetdisk) ListTreePage(ctx context.Context, directory string, start uint64) ([]model.Obj, uint64, error) {
	root := path.Clean(d.GetRootPath())
	access := d.accessToken()
	if !d.Embedded || !d.UseOnlineAPI || access == "" || !path.IsAbs(root) ||
		path.Clean(directory) != directory || (directory != root && !strings.HasPrefix(directory, strings.TrimSuffix(root, "/")+"/")) {
		return nil, 0, errs.CloudPermission
	}
	if d.scanLimitedUntil.Load() > time.Now().Unix() {
		return nil, 0, errs.CloudRateLimit
	}
	response, err := base.NoRedirectClient.R().SetContext(ctx).SetResponseBodyLimit(8 << 20).
		SetQueryParams(map[string]string{
			"method": "listall", "path": directory, "recursion": "1",
			"order": "name", "desc": "0", "web": "0",
			"start": strconv.FormatUint(start, 10), "limit": strconv.Itoa(listPageSize),
			"access_token": access,
		}).Get("https://pan.baidu.com/rest/2.0/xpan/multimedia")
	if err != nil {
		return nil, 0, errs.CloudTransportFailure(err)
	}
	if response.StatusCode() == http.StatusTooManyRequests {
		d.deferScan(response.Header().Get("Retry-After"))
		return nil, 0, errs.CloudRateLimit
	}
	if response.StatusCode() == http.StatusUnauthorized || response.StatusCode() == http.StatusForbidden {
		return nil, 0, errs.CloudPermission
	}
	var page struct {
		Errno   *int    `json:"errno"`
		HasMore *int    `json:"has_more"`
		Cursor  *uint64 `json:"cursor"`
		List    []File  `json:"list"`
	}
	if json.Unmarshal(response.Body(), &page) != nil || page.Errno == nil {
		return nil, 0, errs.CloudUpstream
	}
	if *page.Errno == 31034 {
		d.deferScan(response.Header().Get("Retry-After"))
		return nil, 0, errs.CloudRateLimit
	}
	if *page.Errno == -6 {
		return nil, 0, errs.CloudPermission
	}
	if *page.Errno != 0 || !response.IsSuccess() || page.HasMore == nil ||
		(*page.HasMore != 0 && *page.HasMore != 1) || page.List == nil || len(page.List) > listPageSize {
		return nil, 0, errs.CloudUpstream
	}
	var next uint64
	if *page.HasMore == 1 {
		if page.Cursor == nil || *page.Cursor == 0 || *page.Cursor == start {
			return nil, 0, errs.CloudUpstream
		}
		next = *page.Cursor
	}
	items := make([]model.Obj, 0, len(page.List))
	cachedFiles := make([]File, 0, len(page.List))
	boundary := strings.TrimSuffix(directory, "/") + "/"
	seen := make(map[string]struct{}, len(page.List))
	for _, entry := range page.List {
		name := path.Base(entry.Path)
		if entry.Path == boundary || !strings.HasPrefix(entry.Path, boundary) || path.Clean(entry.Path) != entry.Path ||
			!utf8.ValidString(entry.Path) || strings.ContainsAny(entry.Path, "\\\x00\r\n") ||
			(entry.ServerFilename != "" && entry.ServerFilename != name) ||
			(entry.Isdir != 0 && entry.Isdir != 1) || entry.Size < 0 {
			return nil, 0, errs.CloudUpstream
		}
		if _, duplicate := seen[entry.Path]; duplicate {
			return nil, 0, errs.CloudUpstream
		}
		seen[entry.Path] = struct{}{}
		items = append(items, fileToObj(entry))
		cachedFiles = append(cachedFiles, entry)
	}
	d.objCache().storeTreeBatch(cachedFiles, time.Now())
	return items, next, nil
}
