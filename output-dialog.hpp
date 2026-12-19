// Modified by Church Broadcast Manager on 2026-12-18. Separate platform selection from stream creation.
// Modified by the Church Broadcast Manager project on 2026-12-18. Use independent Qt class identifiers.
// Modified by the Church Broadcast Manager project on 2026-12-18. Restrict destination editing to reviewed RTMPS routes.
#pragma once

#include <QDialog>
#include <QStringList>

class CbmPlatformDialog : public QDialog {
public:
	explicit CbmPlatformDialog(QDialog *parent);
	QString platformId;
};

class CbmOutputDialog : public QDialog {
	Q_OBJECT

public:
	enum { Back = 2 };
	CbmOutputDialog(QDialog *parent, const QString &platformId, const QStringList &otherNames);
	CbmOutputDialog(QDialog *parent, QString name, QString server, QString key, QStringList otherNames,
			bool retainStored = false);

	QString outputName;
	QString outputServer;
	QString outputKey;

private:
	void buildForm(bool editing, const QStringList &otherNames, const QString &platformId = {}, bool retainStored = false);
};
