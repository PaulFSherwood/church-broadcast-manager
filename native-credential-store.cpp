// SPDX-License-Identifier: GPL-2.0-only
// Church Broadcast Manager, 2026-12-19. Versioned binary values for native secret stores.
#include "native-credential-store.hpp"

#include <QCborArray>
#include <QCryptographicHash>

namespace cbm
{

QByteArray NativeCredentialStore::slotId(const CredentialRef &ref)
{
	// A scoped destination has one current record across sensitive setting changes.
	// The original bytes-only interface has separate account and credential-kind slots.
	QCborArray slot{"cbm-credential-1", ref.configuration, ref.profileId.toRfc4122(), ref.destinationId.toRfc4122()};
	if (ref.configuration.isEmpty()) {
		slot.append(ref.binding.platformId);
		slot.append(ref.binding.accountId);
		slot.append(int(ref.binding.kind));
	}
	return QCryptographicHash::hash(slot.toCborValue().toCbor(), QCryptographicHash::Sha256).toHex();
}

QByteArray NativeCredentialStore::encode(const Record &record)
{
	const auto &ref = record.ref;
	const bool scoped = !ref.configuration.isEmpty();
	if (ref.profileId.isNull() || ref.destinationId.isNull() || ref.binding.accountId.trimmed().isEmpty() ||
	    ref.binding.platformId.trimmed().isEmpty() || record.secret.trimmed().isEmpty() ||
	    (ref.binding.kind != CredentialKind::StreamKey && ref.binding.kind != CredentialKind::RefreshToken) ||
	    scoped != record.approval.has_value())
		return {};

	QCborArray approval;
	if (record.approval) {
		const auto &a = *record.approval;
		if (ref.configuration.size() != 32 || ref.binding.kind != CredentialKind::StreamKey ||
		    record.secret.contains('\0') || a.version != 1 || a.revision.isNull() ||
		    a.state < SavedAuthorization::Pending || a.state > SavedAuthorization::Rejected ||
		    a.reviewed.name.trimmed().isEmpty() || a.reviewed.endpoint.isEmpty())
			return {};
		approval = {a.version,	     a.revision.toRfc4122(), int(a.state),
			    a.reviewed.name, a.reviewed.endpoint,    QCborValue::fromJsonValue(a.reviewed.output)};
	}
	const QCborArray fields{1,
				ref.configuration,
				ref.profileId.toRfc4122(),
				ref.destinationId.toRfc4122(),
				ref.binding.platformId,
				ref.binding.accountId,
				int(ref.binding.kind),
				approval,
				record.secret};
	auto bytes = fields.toCborValue().toCbor();
	return bytes.size() <= maxRecordSize ? bytes : QByteArray{};
}

CredentialStore::StoredRead NativeCredentialStore::decode(const CredentialRef &requested, const QByteArray &bytes)
{
	if (bytes.isEmpty() || bytes.size() > maxRecordSize)
		return CredentialError::Corrupt;
	QCborParserError error;
	const auto fields = QCborValue::fromCbor(bytes, &error).toArray();
	if (error.error != QCborError::NoError || fields.size() != 9 || fields.at(0).toInteger() != 1)
		return CredentialError::Corrupt;

	Record record;
	record.ref.configuration = fields.at(1).toByteArray();
	record.ref.profileId = QUuid::fromRfc4122(fields.at(2).toByteArray());
	record.ref.destinationId = QUuid::fromRfc4122(fields.at(3).toByteArray());
	record.ref.binding = {CredentialKind(fields.at(6).toInteger()), fields.at(4).toString(), fields.at(5).toString()};
	if (!(record.ref == requested))
		return CredentialError::Corrupt;
	const auto approval = fields.at(7).toArray();
	if (!approval.isEmpty()) {
		if (approval.size() != 6 || approval.at(0).toInteger() != 1 || !approval.at(5).isMap())
			return CredentialError::Corrupt;
		record.approval =
		    StreamApproval{QUuid::fromRfc4122(approval.at(1).toByteArray()),
				   {approval.at(3).toString(), approval.at(4).toString(), approval.at(5).toJsonValue().toObject()},
				   SavedAuthorization(approval.at(2).toInteger())};
	}
	record.secret = fields.at(8).toByteArray();
	// Reject trailing data, unexpected field types and lossy conversions.
	if (encode(record) != bytes)
		return CredentialError::Corrupt;
	return record;
}

} // namespace cbm
