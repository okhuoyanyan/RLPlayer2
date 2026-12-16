package errs

import (
	"context"
	"encoding/json"
	"errors"
	"net"
	"net/http"
)

// Embedded cloud errors carry only a fixed reason. Provider URLs, response text
// and credentials must stay below the embedded ABI.
var (
	CloudReauth           = errors.New("cloud authorization rejected")
	CloudRenewUnavailable = errors.New("cloud token renewal service unavailable")
	CloudAccessRejected   = errors.New("cloud provider rejected renewed access token")
	CloudPermission       = errors.New("cloud access forbidden")
	CloudRateLimit        = errors.New("cloud rate limited")
	CloudNetwork          = errors.New("cloud network unavailable")
	CloudUpstream         = errors.New("cloud upstream failed")
)

func CloudTransportFailure(err error) error {
	var dns *net.DNSError
	var operation *net.OpError
	var network net.Error
	if errors.Is(err, context.DeadlineExceeded) || errors.As(err, &dns) ||
		errors.As(err, &operation) || (errors.As(err, &network) && network.Timeout()) {
		return CloudNetwork
	}
	return CloudUpstream
}

// A broker's HTTP 401 alone could describe its own credentials. Only the OAuth
// invalid_grant code identifies the user's refresh grant.
func CloudRenewFailure(status int, body []byte) error {
	if status == http.StatusTooManyRequests {
		return CloudRateLimit
	}
	if status >= 500 || status == http.StatusForbidden {
		return CloudRenewUnavailable
	}
	var reply struct {
		Error string `json:"error"`
	}
	if json.Unmarshal(body, &reply) == nil && reply.Error == "invalid_grant" {
		return CloudReauth
	}
	return CloudRenewUnavailable
}

func CloudHTTPFailure(status int) error {
	switch status {
	case http.StatusUnauthorized:
		return CloudReauth
	case http.StatusForbidden:
		return CloudPermission
	case http.StatusTooManyRequests:
		return CloudRateLimit
	}
	return CloudUpstream
}
