/*
 * COPYRIGHT:       See COPYING in the top level directory
 * PROJECT:         ReactOS net command
 * FILE:            base/applications/network/net/cmdStart.c
 * PURPOSE:
 *
 * PROGRAMMERS:     Magnus Olsen (greatlord@reactos.org)
 */

#include "net.h"

/* Service messages from netmsgmsg.mc. */
#define APPERR_3522 3522
#define APPERR_3523 3523
#define APPERR_3524 3524
#define APPERR_3547 3547

/* Enumerate all running services */
static
INT
EnumerateRunningServices(VOID)
{
    SC_HANDLE hManager = NULL;
    SC_HANDLE hService = NULL;
    DWORD dwBufferSize = 0;
    DWORD dwServiceCount;
    DWORD dwResumeHandle = 0;
    LPENUM_SERVICE_STATUSW lpServiceBuffer = NULL;
    INT i;
    INT nError = 0;
    DWORD dwError = ERROR_SUCCESS;
    BOOL ret;

    hManager = OpenSCManagerW(NULL,
                              SERVICES_ACTIVE_DATABASE,
                              SC_MANAGER_ENUMERATE_SERVICE);
    if (hManager == NULL)
    {
        dwError = GetLastError();
        nError = 1;
        goto done;
    }

    ret = EnumServicesStatusW(hManager,
                              SERVICE_WIN32,
                              SERVICE_ACTIVE,
                              NULL,
                              0,
                              &dwBufferSize,
                              &dwServiceCount,
                              &dwResumeHandle);
    if (ret)
    {
        /* Nothing to enumerate ?! */
        goto done;
    }
    dwError = GetLastError();
    if (dwError != ERROR_INSUFFICIENT_BUFFER)
        goto done;

    if (dwBufferSize != 0)
    {
        lpServiceBuffer = HeapAlloc(GetProcessHeap(), 0, dwBufferSize);
        if (lpServiceBuffer != NULL)
        {
            if (EnumServicesStatusW(hManager,
                                    SERVICE_WIN32,
                                    SERVICE_ACTIVE,
                                    lpServiceBuffer,
                                    dwBufferSize,
                                    &dwBufferSize,
                                    &dwServiceCount,
                                    &dwResumeHandle))
            {
                ConPuts(StdOut, L"The following services have been started:\n\n");

                for (i = 0; i < dwServiceCount; i++)
                {
                    ConPrintf(StdOut, L"  %s\n", lpServiceBuffer[i].lpDisplayName);
                }
            }

            HeapFree(GetProcessHeap(), 0, lpServiceBuffer);
        }
    }

done:
    if (hService != NULL)
        CloseServiceHandle(hService);

    if (hManager != NULL)
        CloseServiceHandle(hManager);

     if (dwError != ERROR_SUCCESS)
    {
        /* FIXME: Print proper error message */
        ConPrintf(StdErr, L"Error: %lu\n", dwError);
    }

    return nError;
}

/* StartService returns once the service dispatcher starts ServiceMain. */
static
DWORD
WaitForServiceStart(
    SC_HANDLE Service,
    PCWSTR ServiceName,
    SERVICE_STATUS *Status)
{
    ULONGLONG LastProgress = GetTickCount64();
    DWORD Checkpoint = 0;
    BOOL PrintedProgress = FALSE;

    for (;;)
    {
        ULONGLONG Elapsed;
        DWORD Delay;

        if (!QueryServiceStatus(Service, Status))
            return GetLastError();

        if (Status->dwCurrentState != SERVICE_START_PENDING)
            break;

        if (!PrintedProgress)
        {
            PrintMessageStringV(APPERR_3522, ServiceName);
            ConPuts(StdOut, L".\n");
            PrintedProgress = TRUE;
        }

        if (Status->dwCheckPoint > Checkpoint)
        {
            Checkpoint = Status->dwCheckPoint;
            LastProgress = GetTickCount64();
        }

        Elapsed = GetTickCount64() - LastProgress;
        if (Elapsed > Status->dwWaitHint)
            return ERROR_SERVICE_REQUEST_TIMEOUT;

        /* Use the SCM's recommended polling interval while startup is pending. */
        Delay = min(max(Status->dwWaitHint / 10, 1000), 10000);
        Sleep(Delay);
    }

    if (Status->dwCurrentState == SERVICE_RUNNING)
        return ERROR_SUCCESS;
    if (Status->dwWin32ExitCode != ERROR_SUCCESS)
        return Status->dwWin32ExitCode;
    return ERROR_SERVICE_NOT_ACTIVE;
}

/* Start the service argv[2] */
static
INT
StartOneService(INT argc, WCHAR **argv)
{
    SC_HANDLE hManager = NULL;
    SC_HANDLE hService = NULL;
    LPCWSTR *lpArgVectors = NULL;
    SERVICE_STATUS Status = {0};
    DWORD dwError = ERROR_SUCCESS;
    INT nError = 0;
    INT i;

    hManager = OpenSCManagerW(NULL,
                              SERVICES_ACTIVE_DATABASE,
                              SC_MANAGER_ENUMERATE_SERVICE);
    if (hManager == NULL)
    {
        dwError = GetLastError();
        nError = 1;
        goto done;
    }

    hService = OpenServiceW(hManager,
                            argv[2],
                            SERVICE_START | SERVICE_QUERY_STATUS);
    if (hService == NULL)
    {
        dwError = GetLastError();
        nError = 1;
        goto done;
    }

    lpArgVectors = HeapAlloc(GetProcessHeap(),
                             0,
                             (argc - 2) * sizeof(LPCWSTR));
    if (lpArgVectors == NULL)
    {
        dwError = GetLastError();
        nError = 1;
        goto done;
    }

    for (i = 2; i < argc; i++)
    {
        lpArgVectors[i - 2] = argv[i];
    }

    if (!StartServiceW(hService,
                       (DWORD)argc - 2,
                       lpArgVectors))
    {
        dwError = GetLastError();
        nError = 1;
        goto done;
    }

    dwError = WaitForServiceStart(hService, argv[2], &Status);
    if (dwError == ERROR_SUCCESS)
    {
        PrintMessageStringV(APPERR_3524, argv[2]);
    }
    else
    {
        nError = 2;
        PrintMessageStringV(APPERR_3523, argv[2]);
        if (dwError == ERROR_SERVICE_SPECIFIC_ERROR)
        {
            WCHAR ServiceError[16];

            StringCchPrintfW(ServiceError, ARRAYSIZE(ServiceError), L"%lu",
                             Status.dwServiceSpecificExitCode);
            PrintMessageStringV(APPERR_3547, ServiceError);
            dwError = ERROR_SUCCESS;
        }
    }

done:
    if (lpArgVectors != NULL)
        HeapFree(GetProcessHeap(), 0, (LPVOID)lpArgVectors);

    if (hService != NULL)
        CloseServiceHandle(hService);

    if (hManager != NULL)
        CloseServiceHandle(hManager);

    if (dwError != ERROR_SUCCESS)
    {
        /* FIXME: Print proper error message */
        ConPrintf(StdErr, L"Error: %lu\n", dwError);
    }

    return nError;
}

INT
cmdStart(INT argc, WCHAR **argv)
{
    INT i;

    if (argc == 2)
    {
        return EnumerateRunningServices();
    }

    for (i = 2; i < argc; i++)
    {
        if (_wcsicmp(argv[i], L"/help") == 0)
        {
            PrintMessageString(4381);
            ConPuts(StdOut, L"\n");
            PrintNetMessage(MSG_START_SYNTAX);
            PrintNetMessage(MSG_START_HELP);
            return 1;
        }
    }

    return StartOneService(argc, argv);
}
