package main

import (
	"context"
	"crypto/hmac"
	"crypto/sha1"
	"encoding/hex"
	"encoding/xml"
	"errors"
	"fmt"
	"io"
	"net/http"
	"strconv"
	"strings"
	"time"

	"github.com/OpenListTeam/OpenList/v4/drivers/base"
	"github.com/OpenListTeam/OpenList/v4/internal/driver"
	"github.com/OpenListTeam/OpenList/v4/internal/model"
	"github.com/OpenListTeam/OpenList/v4/internal/op"
)

// China Telecom's public partner Cloud Storage REST API. The app's server
// obtains its own cloud-scope OAuth grant. Desktop only consumes that grant.
// https://id.189.cn/html/api_detail_121.html
type telecomOpen struct {
	model.Storage
	addition telecomAddition
}

type telecomAddition struct {
	driver.RootID
	AppSecret   string `json:"app_secret"`
	AccessToken string `json:"access_token"`
}

func init() { op.RegisterDriver(func() driver.Driver { return &telecomOpen{} }) }

func (d *telecomOpen) Config() driver.Config          { return driver.Config{Name: "189CloudOpen"} }
func (d *telecomOpen) GetAddition() driver.Additional { return &d.addition }
func (d *telecomOpen) GetRootId() string              { return d.addition.RootFolderID }
func (d *telecomOpen) Init(ctx context.Context) error { return nil } // the host validates root listing before saving
func (d *telecomOpen) Drop(context.Context) error     { return nil }

func telecomSignature(secret, token, route, date string) string {
	mac := hmac.New(sha1.New, []byte(secret))
	io.WriteString(mac, "AccessToken="+token+"&Operate=GET&RequestURI="+route+"&Date="+date)
	return strings.ToUpper(hex.EncodeToString(mac.Sum(nil)))
}

func (d *telecomOpen) get(ctx context.Context, route string, query map[string]string, value any) error {
	date := time.Now().UTC().Format(http.TimeFormat)
	res, err := base.NoRedirectClient.R().SetContext(ctx).
		SetQueryParams(query).
		SetHeader("Accept", "application/xml").
		SetHeader("Date", date).
		SetHeader("AccessToken", d.addition.AccessToken).
		SetHeader("Signature", telecomSignature(d.addition.AppSecret, d.addition.AccessToken, route, date)).
		Get("https://api.cloud.189.cn" + route)
	if err != nil {
		return errors.New("天翼开放平台连接失败")
	}
	if res.StatusCode() != http.StatusOK || xml.Unmarshal(res.Body(), value) != nil {
		return fmt.Errorf("天翼开放平台拒绝请求 (HTTP %d)", res.StatusCode())
	}
	return nil
}

type telecomItem struct {
	ID         string `xml:"id"`
	Name       string `xml:"name"`
	Size       int64  `xml:"size"`
	LastChange string `xml:"lastOpTime"`
}

func (d *telecomOpen) List(ctx context.Context, dir model.Obj, _ model.ListArgs) ([]model.Obj, error) {
	const pageSize = 100
	var result []model.Obj
	seen := make(map[string]bool)
	for page := 1; ; page++ {
		var response struct {
			XMLName xml.Name `xml:"listFiles"`
			List    *struct {
				Count   int           `xml:"count"`
				Folders []telecomItem `xml:"folder"`
				Files   []telecomItem `xml:"file"`
			} `xml:"fileList"`
		}
		if err := d.get(ctx, "/listFiles.action", map[string]string{"folderId": dir.GetID(), "pageNum": strconv.Itoa(page), "pageSize": strconv.Itoa(pageSize)}, &response); err != nil {
			return nil, err
		}
		if response.List == nil {
			return nil, errors.New("天翼开放平台未返回目录列表")
		}
		before := len(result)
		for index, entries := range [][]telecomItem{response.List.Folders, response.List.Files} {
			for _, entry := range entries {
				key := strconv.Itoa(index) + ":" + entry.ID
				if entry.ID == "" || entry.Name == "" || seen[key] {
					continue
				}
				seen[key] = true
				modified, _ := time.Parse("2006-01-02 15:04:05", entry.LastChange)
				result = append(result, &model.Object{ID: entry.ID, Name: entry.Name, Size: entry.Size, IsFolder: index == 0, Modified: modified})
			}
		}
		if len(result) >= response.List.Count {
			return result, nil
		}
		if len(result) == before {
			return nil, errors.New("天翼开放平台目录分页未推进")
		}
	}
}

func (d *telecomOpen) Link(ctx context.Context, file model.Obj, _ model.LinkArgs) (*model.Link, error) {
	var response struct {
		XMLName xml.Name `xml:"fileDownloadUrl"`
		URL     string   `xml:",chardata"`
	}
	if err := d.get(ctx, "/getFileDownloadUrl.action", map[string]string{"fileId": file.GetID()}, &response); err != nil {
		return nil, err
	}
	address := strings.TrimSpace(response.URL)
	if address == "" {
		return nil, errors.New("天翼开放平台未返回下载地址")
	}
	return &model.Link{URL: address}, nil
}
