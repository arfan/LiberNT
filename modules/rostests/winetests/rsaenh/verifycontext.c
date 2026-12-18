/*
 * PROJECT:     LiberNT API tests
 * LICENSE:     GPL-3.0-or-later (https://spdx.org/licenses/GPL-3.0-or-later)
 * PURPOSE:     Verify that an ephemeral RSA provider skips DPAPI dependencies
 */

#include <wine/test.h>
#include <wincrypt.h>

START_TEST(verifycontext)
{
    HCRYPTPROV Provider;
    BYTE RandomData[8];
    BOOL Result;

    if (GetModuleHandleW(L"crypt32.dll"))
    {
        skip("crypt32 was loaded before the provider test\n");
        return;
    }

    Result = CryptAcquireContextA(&Provider, NULL, NULL, PROV_RSA_FULL,
                                  CRYPT_VERIFYCONTEXT | CRYPT_SILENT);
    ok(Result, "CryptAcquireContextA failed: %#lx\n", GetLastError());
    if (!Result)
        return;

    ok(!GetModuleHandleW(L"crypt32.dll"), "The temporary provider loaded crypt32\n");
    Result = CryptGenRandom(Provider, sizeof(RandomData), RandomData);
    ok(Result, "CryptGenRandom failed: %#lx\n", GetLastError());
    ok(!GetModuleHandleW(L"crypt32.dll"), "Generating random bytes loaded crypt32\n");
    Result = CryptReleaseContext(Provider, 0);
    ok(Result, "CryptReleaseContext failed: %#lx\n", GetLastError());
    ok(GetModuleHandleW(L"rsaenh.dll") != NULL,
       "The provider module was unloaded after CryptReleaseContext\n");
}
