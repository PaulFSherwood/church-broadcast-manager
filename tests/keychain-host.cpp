// SPDX-License-Identifier: GPL-2.0-only
// CI-only signed OBS diagnostic. No password data, writes, frontend or output calls.
#include <Security/Security.h>
#include <Security/SecTask.h>
#include <obs-module.h>
#include <QSaveFile>
#include <QScopeGuard>
#include <QString>
#include <QUuid>
#include <atomic>
#include <thread>

OBS_DECLARE_MODULE()

// Observe the running process, independently of the on-disk signature check.
static QByteArray codeStatus()
{
	SecCodeRef code = nullptr;
	OSStatus status = SecCodeCopySelf(kSecCSDefaultFlags, &code);
	if (status != errSecSuccess)
		return "code-error=" + QByteArray::number(status);
	const auto releaseCode = qScopeGuard([&] { CFRelease(code); });
	status = SecCodeCheckValidity(code, kSecCSDefaultFlags, nullptr);
	if (status != errSecSuccess)
		return "code-error=" + QByteArray::number(status);
	CFDictionaryRef info = nullptr;
	status = SecCodeCopySigningInformation(code, kSecCSDynamicInformation, &info);
	if (status != errSecSuccess)
		return "code-error=" + QByteArray::number(status);
	const auto releaseInfo = qScopeGuard([&] { CFRelease(info); });
	auto number = static_cast<CFNumberRef>(CFDictionaryGetValue(info, kSecCodeInfoStatus));
	int64_t flags = 0;
	if (!number || CFGetTypeID(number) != CFNumberGetTypeID() || !CFNumberGetValue(number, kCFNumberSInt64Type, &flags))
		return "status-missing=1";
	// XNU kern/cs_blobs.h: CS_VALID, CS_KILL, CS_ENTITLEMENTS_VALIDATED.
	// Diagnostic flags only. The Keychain itself decides access.
	return QByteArray("valid=") + QByteArray::number(bool(flags & 0x1)) +
	       " kill-on-invalid=" + QByteArray::number(bool(flags & 0x200)) +
	       " entitlements-validated=" + QByteArray::number(bool(flags & 0x4000));
}

static QByteArray probe()
{
	auto result = codeStatus();
	SecTaskRef task = SecTaskCreateFromSelf(nullptr);
	if (!task)
		return result + " task-missing=1";
	const auto releaseTask = qScopeGuard([&] { CFRelease(task); });
	auto app = SecTaskCopyValueForEntitlement(task, CFSTR("com.apple.application-identifier"), nullptr);
	if (!app)
		return result + " identity-match=0";
	const auto releaseApp = qScopeGuard([&] { CFRelease(app); });
	if (CFGetTypeID(app) != CFStringGetTypeID() ||
	    QString::fromCFString(static_cast<CFStringRef>(app)) != qEnvironmentVariable("CBM_SIGNED_APP_ID"))
		return result + " identity-match=0";
	result += " identity-match=1";
	auto groups = SecTaskCopyValueForEntitlement(task, CFSTR("keychain-access-groups"), nullptr);
	bool explicitGroup = false;
	if (groups) {
		if (CFGetTypeID(groups) == CFArrayGetTypeID()) {
			auto list = static_cast<CFArrayRef>(groups);
			explicitGroup = CFArrayContainsValue(list, CFRangeMake(0, CFArrayGetCount(list)), app);
		}
		CFRelease(groups);
	}
	result += explicitGroup ? " explicit-group=1" : " explicit-group=0";

	// One exact, freshly generated account. Only request a persistent reference.
	auto account = QUuid::createUuid().toString(QUuid::WithoutBraces).toCFString();
	if (!account)
		return result + " account-missing=1";
	const auto releaseAccount = qScopeGuard([&] { CFRelease(account); });
	auto query = CFDictionaryCreateMutable(nullptr, 0, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
	if (!query)
		return result + " query-missing=1";
	const auto releaseQuery = qScopeGuard([&] { CFRelease(query); });
	CFDictionarySetValue(query, kSecClass, kSecClassGenericPassword);
	CFDictionarySetValue(query, kSecAttrService, CFSTR("io.github.paulfsherwood.church-broadcast-manager.Credential"));
	CFDictionarySetValue(query, kSecAttrAccount, account);
	CFDictionarySetValue(query, kSecAttrAccessGroup, app);
	CFDictionarySetValue(query, kSecUseDataProtectionKeychain, kCFBooleanTrue);
	CFDictionarySetValue(query, kSecAttrSynchronizable, kCFBooleanFalse);
	CFDictionarySetValue(query, kSecMatchLimit, kSecMatchLimitAll);
	CFDictionarySetValue(query, kSecReturnPersistentRef, kCFBooleanTrue);
	CFTypeRef reference = nullptr;
	const auto status = SecItemCopyMatching(query, &reference);
	if (reference)
		CFRelease(reference);
	return result + " lookup-status=" + QByteArray::number(status);
}

bool obs_module_load(void)
{
	if (qgetenv("CBM_CI_PROBE") != "read-only-33.0.3" || qgetenv("GITHUB_ACTIONS") != "true")
		return false;
	const auto path = qEnvironmentVariable("CBM_PROBE_RESULT");
	static std::atomic_flag started = ATOMIC_FLAG_INIT;
	if (path.isEmpty() || started.test_and_set())
		return false;
	std::thread worker([&] {
		const auto result = probe();
		QSaveFile file(path);
		if (file.open(QIODevice::WriteOnly) && file.write(result) == result.size())
			file.commit();
	});
	worker.join();
	return true;
}
