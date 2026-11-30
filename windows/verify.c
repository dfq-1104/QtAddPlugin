#include <windows.h>
#include <stdio.h>

/* Import the WinHTTP entry point. It uses the same container endpoint as the Qt plugin. */
__declspec(dllimport) DWORD __cdecl add_via_http(int a, int b, int *result);

int main(void)
{
    int result;
    DWORD error = add_via_http(2, 3, &result);

    /* Read the output parameter only after the DLL reports success. */
    if (error != ERROR_SUCCESS) {
        fprintf(stderr, "add_via_http failed with Windows error %lu\n", error);
        return 1;
    }

    printf("add(2, 3) = %d\n", result);
    /* Report the expected result through the process exit code. */
    return result == 5 ? 0 : 1;
}
