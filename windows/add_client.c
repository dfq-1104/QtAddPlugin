#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <winhttp.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>

#define ADD_SERVICE_PORT 18085

/* Call the container synchronously. Return a Windows status and write the sum on success. */
__declspec(dllexport) DWORD __cdecl add_via_http(int a, int b, int *result)
{
    HINTERNET session = NULL;
    HINTERNET connection = NULL;
    HINTERNET request = NULL;
    wchar_t path[64];
    char body[32];
    char *end;
    long value;
    DWORD used = 0;
    DWORD status;
    DWORD status_size = sizeof(status);
    DWORD error = ERROR_SUCCESS;

    /* Require an output pointer and check that the formatted path fits. */
    if (result == NULL || swprintf_s(path, _countof(path), L"/add?a=%d&b=%d", a, b) < 0) {
        return ERROR_INVALID_PARAMETER;
    }

    /* Bypass proxies for loopback and set separate resolve, connect, send and receive timeouts. */
    session = WinHttpOpen(L"ContainerAddDemo/1.0", WINHTTP_ACCESS_TYPE_NO_PROXY,
                          WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (session == NULL || !WinHttpSetTimeouts(session, 5000, 5000, 5000, 5000)) {
        error = GetLastError();
        goto done;
    }

    connection = WinHttpConnect(session, L"127.0.0.1", ADD_SERVICE_PORT, 0);
    if (connection == NULL) {
        error = GetLastError();
        goto done;
    }

    /* Requests are children of the connection. Any failure goes through the same cleanup. */
    request = WinHttpOpenRequest(connection, L"GET", path, NULL, WINHTTP_NO_REFERER,
                                 WINHTTP_DEFAULT_ACCEPT_TYPES, 0);
    if (request == NULL ||
        !WinHttpSendRequest(request, WINHTTP_NO_ADDITIONAL_HEADERS, 0,
                            WINHTTP_NO_REQUEST_DATA, 0, 0, 0) ||
        !WinHttpReceiveResponse(request, NULL) ||
        !WinHttpQueryHeaders(request, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                             WINHTTP_HEADER_NAME_BY_INDEX, &status, &status_size,
                             WINHTTP_NO_HEADER_INDEX)) {
        error = GetLastError();
        goto done;
    }

    /* Treat a non-200 status as an HTTP failure before looking for an integer body. */
    if (status != 200) {
        error = ERROR_BAD_NET_RESP;
        goto done;
    }

    /* WinHTTP may deliver the body in chunks. Reserve one byte for the final NUL. */
    while (used < sizeof(body) - 1) {
        DWORD bytes_read;
        DWORD remaining = (DWORD)sizeof(body) - 1 - used;
        if (!WinHttpReadData(request, body + used, remaining, &bytes_read)) {
            error = GetLastError();
            goto done;
        }
        if (bytes_read == 0) {
            break;
        }
        used += bytes_read;
    }

    body[used] = '\0';
    errno = 0;
    /* A Windows long has the int range. Reject overflow, trailing bytes and possible truncation. */
    value = strtol(body, &end, 10);
    if (errno == ERANGE || end == body || end != body + used || used == sizeof(body) - 1) {
        error = ERROR_INVALID_DATA;
        goto done;
    }
    *result = (int)value;

done:
    /* Close the handles that were opened, from the request back to the session. */
    if (request != NULL) {
        WinHttpCloseHandle(request);
    }
    if (connection != NULL) {
        WinHttpCloseHandle(connection);
    }
    if (session != NULL) {
        WinHttpCloseHandle(session);
    }
    return error;
}
