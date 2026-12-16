package _115_open

import (
	"encoding/json"
	"errors"
	"net/http"

	sdk "github.com/OpenListTeam/115-sdk-go"
	"github.com/OpenListTeam/OpenList/v4/internal/errs"
	"strconv"
)

func ParseInt64(v json.Number) (int64, error) {
	i, err := v.Int64()
	if err == nil {
		return i, nil
	}
	f, e1 := v.Float64()
	if e1 == nil {
		return int64(f), nil
	}
	return int64(0), err
}

func parseTime(value string) int64 {
	timestamp, _ := strconv.ParseInt(value, 10, 64)
	return timestamp
}

type grantTransport struct{ next http.RoundTripper }

func (t grantTransport) RoundTrip(req *http.Request) (*http.Response, error) {
	next := t.next
	if next == nil {
		next = http.DefaultTransport
	}
	response, err := next.RoundTrip(req)
	if err != nil {
		return nil, errs.CloudTransportFailure(err)
	}
	// Let the SDK consume API 401 replies so it can still renew its bearer
	// token when an explicit provider code calls for that.
	status := response.StatusCode
	if status == http.StatusForbidden || status == http.StatusTooManyRequests || status >= 500 {
		_ = response.Body.Close()
		return nil, errs.CloudHTTPFailure(status)
	}
	return response, nil
}

func (d *Open115) grantError(err error) error {
	if !d.Embedded || !d.OpenListGrant {
		return err
	}
	for _, safe := range []error{errs.CloudPermission, errs.CloudRateLimit, errs.CloudNetwork} {
		if errors.Is(err, safe) {
			return safe
		}
	}
	var failure *sdk.Error
	// The SDK has already attempted a refresh for this explicit 115 code.
	if errors.As(err, &failure) && failure.Code == 40140116 {
		return errs.CloudReauth
	}
	return errs.CloudTransportFailure(err)
}
