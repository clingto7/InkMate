#pragma once

#include <QDialog>
#include <QJsonArray>
#include <QJsonObject>
#include <QString>

class QComboBox;
class QLabel;
class QLineEdit;
class QListWidget;
class QNetworkAccessManager;
class QPushButton;

class ProviderDialog : public QDialog {
public:
    explicit ProviderDialog(const QString &backendUrl, QWidget *parent = nullptr);

private:
    void fetchProviders();
    void applySnapshot(const QJsonObject &snapshot);
    void populateForm(const QJsonObject &provider);
    QJsonObject currentProviderObject() const;
    void saveProvider(bool activate);
    void testConnection();
    void clearSavedKey();
    void openKeyUrl();
    void setBusy(bool busy, const QString &message = {});
    void showStatus(const QString &message, bool isError = false);

    QString m_backendUrl;
    QString m_activeProvider;
    QString m_selectedId;
    QJsonArray m_providers;
    QStringList m_fallbackOrder;

    QNetworkAccessManager *m_network = nullptr;
    QLabel *m_summaryLabel = nullptr;
    QListWidget *m_list = nullptr;
    QLabel *m_titleLabel = nullptr;
    QLabel *m_readyLabel = nullptr;
    QPushButton *m_getKeyButton = nullptr;
    QLineEdit *m_apiKeyEdit = nullptr;
    QPushButton *m_toggleKeyButton = nullptr;
    QPushButton *m_clearKeyButton = nullptr;
    QComboBox *m_modelCombo = nullptr;
    QLineEdit *m_endpointEdit = nullptr;
    QComboBox *m_thinkingCombo = nullptr;
    QComboBox *m_fallbackCombo = nullptr;
    QLabel *m_statusLabel = nullptr;
    QPushButton *m_refreshButton = nullptr;
    QPushButton *m_testButton = nullptr;
    QPushButton *m_saveButton = nullptr;
    QPushButton *m_activateButton = nullptr;
};
