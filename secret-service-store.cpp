// SPDX-License-Identifier: GPL-2.0-only
// Church Broadcast Manager, 2026-12-19. No desktop credential enumeration or filesystem fallback.
#include <libsecret/secret.h>
#include "secret-service-store.hpp"
#include <QScopeGuard>

namespace cbm
{

static const SecretSchema schema = [] {
	SecretSchema value{};
	value.name = "io.github.paulfsherwood.church-broadcast-manager.Credential";
	value.attributes[0] = {"slot", SECRET_SCHEMA_ATTRIBUTE_STRING};
	return value;
}();

static CredentialError failure(const GError *error)
{
	if (g_error_matches(error, SECRET_ERROR, SECRET_ERROR_IS_LOCKED))
		return CredentialError::Locked;
	if (g_error_matches(error, G_IO_ERROR, G_IO_ERROR_PERMISSION_DENIED) ||
	    g_error_matches(error, G_DBUS_ERROR, G_DBUS_ERROR_ACCESS_DENIED))
		return CredentialError::AccessDenied;
	if (g_error_matches(error, G_IO_ERROR, G_IO_ERROR_CANCELLED))
		return CredentialError::Stale;
	if (g_error_matches(error, SECRET_ERROR, SECRET_ERROR_ALREADY_EXISTS))
		return CredentialError::Ambiguous;
	// Never include a provider-supplied message in a diagnostic.
	return CredentialError::Unavailable;
}

struct SecretServiceStore::Context {
	GCancellable *cancel = g_cancellable_new();
	~Context() { g_object_unref(cancel); }
};

SecretServiceStore::SecretServiceStore() : context(std::make_unique<Context>())
{
}
SecretServiceStore::~SecretServiceStore() = default;
void SecretServiceStore::cancel()
{
	g_cancellable_cancel(context->cancel);
}

CredentialWrite SecretServiceStore::access(Operation operation, Record &record)
{
	auto cancel = context->cancel;
	if (g_cancellable_is_cancelled(cancel))
		return CredentialError::Stale;
	g_autoptr(GError) error = nullptr;
	// New proxies avoid a cached unlocked item or secret after a lock or service restart.
	g_autoptr(SecretService) service =
	    secret_service_open_sync(SECRET_TYPE_SERVICE, "org.freedesktop.secrets", SECRET_SERVICE_OPEN_SESSION, cancel, &error);
	if (!service)
		return failure(error);
	auto algorithm = secret_service_get_session_algorithms(service);
	if (!algorithm || !*algorithm || g_str_equal(algorithm, "plain"))
		return CredentialError::Unavailable;

	g_autoptr(SecretCollection) collection =
	    secret_collection_for_alias_sync(service, SECRET_COLLECTION_DEFAULT, SECRET_COLLECTION_NONE, cancel, &error);
	if (!collection)
		return failure(error);
	if (secret_collection_get_locked(collection))
		return CredentialError::Locked;
	g_autoptr(SecretCollection) transient =
	    secret_collection_for_alias_sync(service, SECRET_COLLECTION_SESSION, SECRET_COLLECTION_NONE, cancel, &error);
	if (error || (transient && g_str_equal(g_dbus_proxy_get_object_path(G_DBUS_PROXY(collection)),
					       g_dbus_proxy_get_object_path(G_DBUS_PROXY(transient)))))
		return failure(error);

	const auto slot = slotId(record.ref);
	g_autoptr(GHashTable) attributes = secret_attributes_build(&schema, "slot", slot.constData(), nullptr);
	if (!attributes)
		return CredentialError::InvalidRequest;
	// Match all, including locked items. Never load another item's secret to disambiguate.
	GList *items = secret_service_search_sync(service, &schema, attributes, SECRET_SEARCH_ALL, cancel, &error);
	const auto release = qScopeGuard([&] { g_list_free_full(items, g_object_unref); });
	if (error)
		return failure(error);
	if (items && items->next)
		return CredentialError::Ambiguous;
	SecretItem *item = items ? SECRET_ITEM(items->data) : nullptr;
	if (item) {
		if (secret_item_get_locked(item))
			return CredentialError::Locked;
		// Refuse a match in a different collection, including the session collection.
		GList *local = secret_collection_search_sync(collection, &schema, attributes, SECRET_SEARCH_ALL, cancel, &error);
		const auto freeLocal = qScopeGuard([&] { g_list_free_full(local, g_object_unref); });
		if (error)
			return failure(error);
		if (!local || local->next ||
		    !g_str_equal(g_dbus_proxy_get_object_path(G_DBUS_PROXY(item)),
				 g_dbus_proxy_get_object_path(G_DBUS_PROXY(local->data))))
			return CredentialError::Ambiguous;
		if (!secret_item_load_secret_sync(item, cancel, &error))
			return failure(error);
		g_autoptr(SecretValue) value = secret_item_get_secret(item);
		if (!value)
			return CredentialError::Unavailable;
		gsize length = 0;
		const char *data = secret_value_get(value, &length);
		if (!data || !length || length > maxRecordSize)
			return CredentialError::Corrupt;
		auto stored = decode(record.ref, QByteArray::fromRawData(data, qsizetype(length)));
		if (auto problem = std::get_if<CredentialError>(&stored))
			return *problem;
		if (operation == Operation::Read) {
			record = std::move(std::get<Record>(stored));
			return {};
		}
		if (operation == Operation::Erase) {
			if (!secret_item_delete_sync(item, cancel, &error))
				return failure(error);
			return {};
		}
	} else if (operation != Operation::Write) {
		return CredentialError::Missing;
	}

	auto bytes = encode(record);
	if (bytes.isEmpty())
		return CredentialError::InvalidRequest;
	g_autoptr(SecretValue) value = secret_value_new(bytes.constData(), bytes.size(), "application/octet-stream");
	bytes.fill(0);
	if (!value)
		return CredentialError::Failed;
	if (item) {
		if (!secret_item_set_secret_sync(item, value, cancel, &error))
			return failure(error);
	} else {
		// Do not let the provider choose a matching item to overwrite.
		g_autoptr(SecretItem) created = secret_item_create_sync(collection, &schema, attributes, "Church Broadcast Manager",
									value, SECRET_ITEM_CREATE_NONE, cancel, &error);
		if (!created)
			return failure(error);
	}
	return {};
}

CredentialStore::StoredRead SecretServiceStore::load(const CredentialRef &ref)
{
	Record record{ref, {}};
	if (auto error = access(Operation::Read, record))
		return *error;
	return record;
}

CredentialWrite SecretServiceStore::replace(const Record &record)
{
	auto copy = record;
	return access(Operation::Write, copy);
}

CredentialWrite SecretServiceStore::erase(const CredentialRef &ref)
{
	Record record{ref, {}};
	return access(Operation::Erase, record);
}

} // namespace cbm
