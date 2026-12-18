/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-3.0-or-later (https://spdx.org/licenses/GPL-3.0-or-later)
 * PURPOSE:     Test that NET START waits for the service's startup result
 */

#include <apitest.h>
#include <winsvc.h>
#include <strsafe.h>

static CHAR ServiceName[64];
static CHAR PendingName[84];
static CHAR ReleaseName[84];
static HANDLE OutputRead;
static HANDLE OutputReady;

static VOID
BuildEventNames(VOID)
{
    StringCchPrintfA(PendingName, ARRAYSIZE(PendingName), "Global\\%s-pending", ServiceName);
    StringCchPrintfA(ReleaseName, ARRAYSIZE(ReleaseName), "Global\\%s-release", ServiceName);
}

static VOID WINAPI
ServiceControl(DWORD Control)
{
    UNREFERENCED_PARAMETER(Control);
}

static VOID WINAPI
TestServiceMain(DWORD Argc, LPSTR *Argv)
{
    SERVICE_STATUS Status = {0};
    SERVICE_STATUS_HANDLE StatusHandle;
    HANDLE Pending, Release;

    UNREFERENCED_PARAMETER(Argc);
    UNREFERENCED_PARAMETER(Argv);

    Pending = OpenEventA(EVENT_MODIFY_STATE, FALSE, PendingName);
    Release = OpenEventA(SYNCHRONIZE, FALSE, ReleaseName);
    StatusHandle = RegisterServiceCtrlHandlerA(ServiceName, ServiceControl);
    if (StatusHandle)
    {
        Status.dwServiceType = SERVICE_WIN32_OWN_PROCESS;
        Status.dwCurrentState = SERVICE_START_PENDING;
        Status.dwCheckPoint = 1;
        Status.dwWaitHint = 30000;
        if (Pending && Release && SetServiceStatus(StatusHandle, &Status))
        {
            SetEvent(Pending);
            WaitForSingleObject(Release, INFINITE);
        }

        Status.dwCurrentState = SERVICE_STOPPED;
        Status.dwWin32ExitCode = ERROR_SERVICE_SPECIFIC_ERROR;
        Status.dwServiceSpecificExitCode = 42;
        Status.dwCheckPoint = 0;
        Status.dwWaitHint = 0;
        SetServiceStatus(StatusHandle, &Status);
    }

    if (Pending)
        CloseHandle(Pending);
    if (Release)
        CloseHandle(Release);
}

static DWORD WINAPI
ReadNetOutput(LPVOID Parameter)
{
    BYTE Buffer[256];
    DWORD Size;

    UNREFERENCED_PARAMETER(Parameter);

    while (ReadFile(OutputRead, Buffer, sizeof(Buffer), &Size, NULL) && Size)
        SetEvent(OutputReady);

    return 0;
}

START_TEST(NetStartCommand)
{
    SERVICE_TABLE_ENTRYA Table[] = {{ServiceName, TestServiceMain}, {NULL, NULL}};
    CHAR Image[MAX_PATH], Binary[MAX_PATH + 96], Net[MAX_PATH], Command[MAX_PATH + 80];
    SECURITY_ATTRIBUTES Inherit = {sizeof(Inherit), NULL, TRUE};
    STARTUPINFOA Startup = {0};
    PROCESS_INFORMATION Process = {0};
    SERVICE_STATUS Status;
    SC_HANDLE Manager = NULL, Service = NULL;
    HANDLE Pending = NULL, Release = NULL, OutputWrite = NULL, Reader = NULL;
    HANDLE Wait[2];
    DWORD Result, ExitCode;
    int Argc;
    char **Argv;

    Argc = winetest_get_mainargs(&Argv);
    if (Argc == 4 && lstrcmpA(Argv[2], "service") == 0)
    {
        StringCchCopyA(ServiceName, ARRAYSIZE(ServiceName), Argv[3]);
        BuildEventNames();
        StartServiceCtrlDispatcherA(Table);
        return;
    }

    Manager = OpenSCManagerA(NULL, NULL, SC_MANAGER_CREATE_SERVICE);
    if (!Manager && GetLastError() == ERROR_ACCESS_DENIED)
    {
        skip("Creating a test service requires administrator privileges\n");
        return;
    }
    ok(Manager != NULL, "OpenSCManager failed: %lu\n", GetLastError());
    if (!Manager)
        return;

    StringCchPrintfA(ServiceName, ARRAYSIZE(ServiceName), "LiberNTPendingProbe%lu", GetCurrentProcessId());
    BuildEventNames();
    Pending = CreateEventA(NULL, TRUE, FALSE, PendingName);
    Release = CreateEventA(NULL, TRUE, FALSE, ReleaseName);
    OutputReady = CreateEventA(NULL, TRUE, FALSE, NULL);
    ok(Pending && Release && OutputReady, "CreateEvent failed: %lu\n", GetLastError());
    if (!Pending || !Release || !OutputReady)
        goto Cleanup;

    Result = GetModuleFileNameA(NULL, Image, ARRAYSIZE(Image));
    ok(Result && Result < ARRAYSIZE(Image), "GetModuleFileName failed: %lu\n", GetLastError());
    if (!Result || Result >= ARRAYSIZE(Image))
        goto Cleanup;
    StringCchPrintfA(Binary, ARRAYSIZE(Binary), "\"%s\" NetStartCommand service %s", Image, ServiceName);
    Service = CreateServiceA(Manager, ServiceName, ServiceName, DELETE | SERVICE_QUERY_STATUS,
                             SERVICE_WIN32_OWN_PROCESS, SERVICE_DEMAND_START, SERVICE_ERROR_NORMAL,
                             Binary, NULL, NULL, NULL, NULL, NULL);
    ok(Service != NULL, "CreateService failed: %lu\n", GetLastError());
    if (!Service)
        goto Cleanup;

    Result = GetSystemDirectoryA(Net, ARRAYSIZE(Net));
    ok(Result && Result < ARRAYSIZE(Net) - sizeof("\\net.exe"), "GetSystemDirectory failed: %lu\n", GetLastError());
    if (!Result || Result >= ARRAYSIZE(Net) - sizeof("\\net.exe"))
        goto Cleanup;
    StringCchCatA(Net, ARRAYSIZE(Net), "\\net.exe");
    StringCchPrintfA(Command, ARRAYSIZE(Command), "\"%s\" start %s", Net, ServiceName);

    Result = CreatePipe(&OutputRead, &OutputWrite, &Inherit, 0) &&
             SetHandleInformation(OutputRead, HANDLE_FLAG_INHERIT, 0);
    ok(Result, "Creating the output pipe failed: %lu\n", GetLastError());
    if (!Result)
        goto Cleanup;
    Reader = CreateThread(NULL, 0, ReadNetOutput, NULL, 0, NULL);
    ok(Reader != NULL, "CreateThread failed: %lu\n", GetLastError());
    if (!Reader)
        goto Cleanup;

    Startup.cb = sizeof(Startup);
    Startup.dwFlags = STARTF_USESTDHANDLES;
    Startup.hStdInput = GetStdHandle(STD_INPUT_HANDLE);
    Startup.hStdOutput = Startup.hStdError = OutputWrite;
    Result = CreateProcessA(Net, Command, NULL, NULL, TRUE, 0, NULL, NULL, &Startup, &Process);
    ok(Result, "CreateProcess(net.exe) failed: %lu\n", GetLastError());
    if (!Result)
        goto Cleanup;
    CloseHandle(OutputWrite);
    OutputWrite = NULL;

    Wait[0] = Pending;
    Wait[1] = Process.hProcess;
    Result = WaitForMultipleObjects(ARRAYSIZE(Wait), Wait, FALSE, INFINITE);
    ok(Result == WAIT_OBJECT_0, "NET START exited before the service signaled START_PENDING: %lu\n", Result);
    if (Result == WAIT_OBJECT_0)
    {
        Result = QueryServiceStatus(Service, &Status);
        ok(Result && Status.dwCurrentState == SERVICE_START_PENDING,
           "Expected START_PENDING while the service was gated, got %lu\n",
           Result ? Status.dwCurrentState : 0);

        /* Windows prints startup progress while the service is still pending. */
        Wait[0] = OutputReady;
        Result = WaitForMultipleObjects(ARRAYSIZE(Wait), Wait, FALSE, INFINITE);
        ok(Result == WAIT_OBJECT_0 && WaitForSingleObject(Process.hProcess, 0) == WAIT_TIMEOUT,
           "NET START exited before the service could report the startup failure\n");
    }

    SetEvent(Release);
    WaitForSingleObject(Process.hProcess, INFINITE);
    Result = GetExitCodeProcess(Process.hProcess, &ExitCode);
    ok(Result && ExitCode == 2, "NET START returned %lu for a service-specific failure\n",
       Result ? ExitCode : MAXDWORD);

Cleanup:
    if (Release)
        SetEvent(Release);
    if (OutputWrite)
        CloseHandle(OutputWrite);
    if (Reader)
    {
        WaitForSingleObject(Reader, INFINITE);
        CloseHandle(Reader);
    }
    if (OutputRead)
        CloseHandle(OutputRead);
    if (Process.hThread)
        CloseHandle(Process.hThread);
    if (Process.hProcess)
        CloseHandle(Process.hProcess);
    if (Service)
    {
        Result = DeleteService(Service);
        ok(Result, "DeleteService failed: %lu\n", GetLastError());
        CloseServiceHandle(Service);
    }
    CloseServiceHandle(Manager);
    if (Pending)
        CloseHandle(Pending);
    if (Release)
        CloseHandle(Release);
    if (OutputReady)
        CloseHandle(OutputReady);
}
