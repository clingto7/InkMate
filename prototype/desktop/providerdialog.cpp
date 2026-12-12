#include "providerdialog.h"

#include <QComboBox>
#include <QDesktopServices>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QJsonDocument>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QNetworkAccessManager>
#include <QNetworkProxy>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QPushButton>
#include <QSignalBlocker>
#include <QUrl>
#include <QVBoxLayout>

namespace {
QString missingLabel(const QString &missing) {
    if (missing == "key") return "需要填写 API Key";
    if (missing == "model") return "请选择或填写模型 ID";
    if (missing == "endpoint") return "需要填写接口地址";
    if (missing == "address") return "接口地址无效（远端须 HTTPS）";
    return "配置就绪";
}

QNetworkRequest jsonRequest(const QString &url) {
    QNetworkRequest req{QUrl(url)};
    req.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
    req.setTransferTimeout(15000);
    return req;
}

QString extractErrorMessage(QNetworkReply *reply, const QByteArray &body) {
    const auto doc = QJsonDocument::fromJson(body);
    if (doc.isObject()) {
        const auto obj = doc.object();
        if (obj.contains("detail")) return obj.value("detail").toString();
        if (obj.contains("message")) return obj.value("message").toString();
    }
    return reply->errorString();
}
}  // namespace

ProviderDialog::ProviderDialog(const QString &backendUrl, QWidget *parent)
    : QDialog(parent), m_backendUrl(backendUrl) {
    while (m_backendUrl.endsWith('/')) m_backendUrl.chop(1);

    setObjectName("providerDialog");
    setWindowTitle("模型与供应商");
    resize(740, 480);

    m_network = new QNetworkAccessManager(this);
    m_network->setProxy(QNetworkProxy::NoProxy);

    auto *root = new QVBoxLayout(this);
    root->setSpacing(10);

    auto *header = new QHBoxLayout;
    m_summaryLabel = new QLabel("正在读取后端供应商配置…", this);
    m_summaryLabel->setObjectName("providerSummary");
    m_refreshButton = new QPushButton("刷新", this);
    header->addWidget(m_summaryLabel, 1);
    header->addWidget(m_refreshButton);
    root->addLayout(header);

    auto *split = new QHBoxLayout;
    split->setSpacing(12);

    m_list = new QListWidget(this);
    m_list->setObjectName("providerList");
    m_list->setFixedWidth(220);
    split->addWidget(m_list);

    auto *detail = new QWidget(this);
    auto *detailLayout = new QVBoxLayout(detail);
    detailLayout->setContentsMargins(0, 0, 0, 0);
    detailLayout->setSpacing(8);

    auto *titleRow = new QHBoxLayout;
    m_titleLabel = new QLabel("选择左侧供应商", detail);
    QFont titleFont = m_titleLabel->font();
    titleFont.setPointSize(14);
    titleFont.setBold(true);
    m_titleLabel->setFont(titleFont);
    m_readyLabel = new QLabel(detail);
    m_getKeyButton = new QPushButton("获取密钥", detail);
    m_getKeyButton->setFlat(true);
    titleRow->addWidget(m_titleLabel);
    titleRow->addWidget(m_readyLabel);
    titleRow->addStretch();
    titleRow->addWidget(m_getKeyButton);
    detailLayout->addLayout(titleRow);

    auto *form = new QFormLayout;
    form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);

    auto *keyRow = new QHBoxLayout;
    m_apiKeyEdit = new QLineEdit(detail);
    m_apiKeyEdit->setObjectName("providerApiKey");
    m_apiKeyEdit->setEchoMode(QLineEdit::Password);
    m_toggleKeyButton = new QPushButton("显示", detail);
    m_toggleKeyButton->setCheckable(true);
    m_clearKeyButton = new QPushButton("清除", detail);
    keyRow->addWidget(m_apiKeyEdit, 1);
    keyRow->addWidget(m_toggleKeyButton);
    keyRow->addWidget(m_clearKeyButton);
    form->addRow("API Key", keyRow);

    m_modelCombo = new QComboBox(detail);
    m_modelCombo->setObjectName("providerModel");
    m_modelCombo->setEditable(true);
    m_modelCombo->setInsertPolicy(QComboBox::NoInsert);
    form->addRow("模型 ID", m_modelCombo);

    m_endpointEdit = new QLineEdit(detail);
    m_endpointEdit->setObjectName("providerEndpoint");
    form->addRow("接口地址", m_endpointEdit);

    m_thinkingCombo = new QComboBox(detail);
    m_thinkingCombo->setObjectName("providerThinking");
    m_thinkingCombo->addItem("关闭（推荐，页边提示更快）", "off");
    m_thinkingCombo->addItem("服务默认", "default");
    m_thinkingCombo->addItem("开启思考", "on");
    form->addRow("思考模式", m_thinkingCombo);

    m_fallbackCombo = new QComboBox(detail);
    m_fallbackCombo->setObjectName("providerFallback");
    form->addRow("故障备选", m_fallbackCombo);

    detailLayout->addLayout(form);

    m_statusLabel = new QLabel(detail);
    m_statusLabel->setObjectName("providerStatus");
    m_statusLabel->setWordWrap(true);
    detailLayout->addWidget(m_statusLabel);
    detailLayout->addStretch();

    auto *actionRow = new QHBoxLayout;
    m_testButton = new QPushButton("测试连接", detail);
    m_testButton->setObjectName("providerTest");
    m_saveButton = new QPushButton("保存配置", detail);
    m_saveButton->setObjectName("providerSave");
    m_activateButton = new QPushButton("设为当前模型", detail);
    m_activateButton->setObjectName("providerActivate");
    auto *closeButton = new QPushButton("关闭", detail);
    actionRow->addWidget(m_testButton);
    actionRow->addStretch();
    actionRow->addWidget(m_saveButton);
    actionRow->addWidget(m_activateButton);
    actionRow->addWidget(closeButton);
    detailLayout->addLayout(actionRow);

    split->addWidget(detail, 1);
    root->addLayout(split, 1);

    connect(m_refreshButton, &QPushButton::clicked, this, [this] { fetchProviders(); });
    connect(m_list, &QListWidget::currentRowChanged, this, [this](int row) {
        if (row < 0 || row >= m_providers.size()) return;
        const auto obj = m_providers.at(row).toObject();
        m_selectedId = obj.value("id").toString();
        populateForm(obj);
        showStatus("");
    });
    connect(m_toggleKeyButton, &QPushButton::toggled, this, [this](bool visible) {
        m_apiKeyEdit->setEchoMode(visible ? QLineEdit::Normal : QLineEdit::Password);
        m_toggleKeyButton->setText(visible ? "隐藏" : "显示");
    });
    connect(m_clearKeyButton, &QPushButton::clicked, this, [this] { clearSavedKey(); });
    connect(m_getKeyButton, &QPushButton::clicked, this, [this] { openKeyUrl(); });
    connect(m_testButton, &QPushButton::clicked, this, [this] { testConnection(); });
    connect(m_saveButton, &QPushButton::clicked, this, [this] { saveProvider(false); });
    connect(m_activateButton, &QPushButton::clicked, this, [this] { saveProvider(true); });
    connect(closeButton, &QPushButton::clicked, this, &QDialog::accept);

    fetchProviders();
}

QJsonObject ProviderDialog::currentProviderObject() const {
    for (const auto &entry : m_providers) {
        const auto obj = entry.toObject();
        if (obj.value("id").toString() == m_selectedId) return obj;
    }
    return {};
}

void ProviderDialog::setBusy(bool busy, const QString &message) {
    m_refreshButton->setEnabled(!busy);
    m_testButton->setEnabled(!busy && !m_selectedId.isEmpty());
    m_saveButton->setEnabled(!busy && !m_selectedId.isEmpty());
    m_activateButton->setEnabled(!busy && !m_selectedId.isEmpty());
    m_clearKeyButton->setEnabled(!busy && !m_selectedId.isEmpty());
    if (!message.isEmpty()) showStatus(message, false);
}

void ProviderDialog::showStatus(const QString &message, bool isError) {
    m_statusLabel->setText(message);
    m_statusLabel->setStyleSheet(isError ? "color: #9e2a2b;" : "color: #275b4d;");
}

void ProviderDialog::fetchProviders() {
    setBusy(true, "正在读取配置…");
    auto *reply = m_network->get(jsonRequest(m_backendUrl + "/api/v1/providers"));
    connect(reply, &QNetworkReply::finished, this, [this, reply] {
        reply->deleteLater();
        const auto body = reply->readAll();
        if (reply->error() != QNetworkReply::NoError) {
            setBusy(false);
            m_summaryLabel->setText("无法连接后端：" + m_backendUrl);
            showStatus("连接后端失败：" + extractErrorMessage(reply, body), true);
            return;
        }
        const auto doc = QJsonDocument::fromJson(body);
        if (!doc.isObject()) {
            setBusy(false);
            showStatus("后端返回的供应商配置格式无效", true);
            return;
        }
        applySnapshot(doc.object());
        setBusy(false);
    });
}

void ProviderDialog::applySnapshot(const QJsonObject &snapshot) {
    m_activeProvider = snapshot.value("activeProvider").toString();
    m_providers = snapshot.value("providers").toArray();
    m_fallbackOrder.clear();
    for (const auto &item : snapshot.value("fallbackOrder").toArray()) {
        if (item.isString()) m_fallbackOrder.append(item.toString());
    }
    if (m_selectedId.isEmpty() || currentProviderObject().isEmpty()) {
        m_selectedId = m_activeProvider;
    }

    QString activeName = m_activeProvider;
    QString activeModel;
    int targetRow = 0;
    {
        QSignalBlocker blocker(m_list);
        m_list->clear();
        for (int i = 0; i < m_providers.size(); ++i) {
            const auto obj = m_providers.at(i).toObject();
            const auto id = obj.value("id").toString();
            const auto name = obj.value("name").toString(id);
            const bool isActive = obj.value("isActive").toBool();
            const bool ready = obj.value("ready").toBool();
            const auto missing = obj.value("missing").toString();
            if (isActive) {
                activeName = name;
                activeModel = obj.value("model").toString();
                if (activeModel.isEmpty()) activeModel = obj.value("defaultModel").toString();
            }
            if (id == m_selectedId) targetRow = i;

            QString badge = isActive ? "[当前]" : ready ? "[就绪]"
                          : missing == "key" ? "[缺密钥]"
                          : "[未配]";
            m_list->addItem(QString("%1  %2").arg(name, badge));
        }
        if (m_list->count() > 0) m_list->setCurrentRow(targetRow);
    }

    m_summaryLabel->setText(
        QString("后端：%1   |   当前：%2 (%3)")
            .arg(m_backendUrl, activeName, activeModel.isEmpty() ? "未指定" : activeModel));
    populateForm(currentProviderObject());
}

void ProviderDialog::populateForm(const QJsonObject &provider) {
    if (provider.isEmpty()) return;
    const auto id = provider.value("id").toString();
    const auto name = provider.value("name").toString(id);
    const bool ready = provider.value("ready").toBool();
    const bool hasKey = provider.value("hasKey").toBool();
    const bool keyOptional = provider.value("keyOptional").toBool();
    const auto keyHint = provider.value("keyHint").toString();
    const auto missing = provider.value("missing").toString();
    const auto keyUrl = provider.value("keyUrl").toString();

    m_titleLabel->setText(name);
    m_readyLabel->setText(ready ? "· 就绪" : "· " + missingLabel(missing));
    m_readyLabel->setStyleSheet(ready ? "color: #275b4d;" : "color: #9e2a2b;");
    m_getKeyButton->setVisible(!keyUrl.isEmpty());

    m_apiKeyEdit->clear();
    m_apiKeyEdit->setEnabled(id != "mock");
    if (id == "mock") {
        m_apiKeyEdit->setPlaceholderText("离线确定性 Mock 通道无需密钥");
    } else if (hasKey) {
        m_apiKeyEdit->setPlaceholderText(QString("已保存 %1（留空保持不变，粘贴新密钥覆盖）").arg(keyHint));
    } else if (keyOptional) {
        m_apiKeyEdit->setPlaceholderText("可选；本机服务通常可留空");
    } else {
        m_apiKeyEdit->setPlaceholderText("粘贴 API Key（保存时自动清理空格/换行）");
    }
    m_clearKeyButton->setEnabled(hasKey && id != "mock");

    m_modelCombo->clear();
    const auto models = provider.value("models").toArray();
    for (const auto &m : models) {
        if (m.isString() && !m.toString().isEmpty()) m_modelCombo->addItem(m.toString());
    }
    QString currentModel = provider.value("model").toString();
    if (currentModel.isEmpty()) currentModel = provider.value("defaultModel").toString();
    m_modelCombo->setEditText(currentModel);
    m_modelCombo->setEnabled(id != "mock");

    const auto customUrl = provider.value("baseUrl").toString();
    const auto defaultUrl = provider.value("defaultBaseUrl").toString();
    m_endpointEdit->setText(customUrl);
    m_endpointEdit->setPlaceholderText(defaultUrl.isEmpty() ? "https://.../v1 或 http://127.0.0.1:..." : defaultUrl + "（留空使用预设）");
    m_endpointEdit->setEnabled(id != "mock");

    const auto thinking = provider.value("thinking").toString("off");
    const int thinkingIndex = m_thinkingCombo->findData(thinking);
    m_thinkingCombo->setCurrentIndex(thinkingIndex >= 0 ? thinkingIndex : 0);
    m_thinkingCombo->setEnabled(id != "mock");

    {
        QSignalBlocker blocker(m_fallbackCombo);
        m_fallbackCombo->clear();
        m_fallbackCombo->addItem("不自动切换", "");
        for (const auto &entry : m_providers) {
            const auto obj = entry.toObject();
            const auto candidateId = obj.value("id").toString();
            if (candidateId == id || candidateId == "mock") continue;
            const auto candidateName = obj.value("name").toString(candidateId);
            m_fallbackCombo->addItem(candidateName, candidateId);
        }
        const auto currentFallback = m_fallbackOrder.value(0);
        const int fbIdx = m_fallbackCombo->findData(currentFallback);
        m_fallbackCombo->setCurrentIndex(fbIdx >= 0 ? fbIdx : 0);
    }
}

void ProviderDialog::saveProvider(bool activate) {
    if (m_selectedId.isEmpty()) return;
    QJsonObject payload;
    payload["baseUrl"] = m_endpointEdit->text().trimmed();
    payload["model"] = m_modelCombo->currentText().trimmed();
    const auto rawKey = m_apiKeyEdit->text();
    if (!rawKey.trimmed().isEmpty()) payload["apiKey"] = rawKey;
    const auto thinking = m_thinkingCombo->currentData().toString();
    payload["thinking"] = thinking.isEmpty() ? QStringLiteral("off") : thinking;
    payload["activate"] = activate;

    QJsonArray fallback;
    const auto chosenFallback = m_fallbackCombo->currentData().toString();
    if (!chosenFallback.isEmpty() && chosenFallback != m_selectedId) fallback.append(chosenFallback);
    payload["fallbackOrder"] = fallback;

    setBusy(true, activate ? "正在保存并切换当前模型…" : "正在保存配置…");
    auto *reply = m_network->put(
        jsonRequest(m_backendUrl + "/api/v1/providers/" + m_selectedId),
        QJsonDocument(payload).toJson(QJsonDocument::Compact));
    connect(reply, &QNetworkReply::finished, this, [this, reply, activate] {
        reply->deleteLater();
        const auto body = reply->readAll();
        setBusy(false);
        if (reply->error() != QNetworkReply::NoError) {
            showStatus("保存失败：" + extractErrorMessage(reply, body), true);
            return;
        }
        const auto doc = QJsonDocument::fromJson(body);
        if (doc.isObject()) applySnapshot(doc.object());
        showStatus(activate ? "已保存并切换为当前模型。" : "配置已保存。", false);
    });
}

void ProviderDialog::clearSavedKey() {
    if (m_selectedId.isEmpty()) return;
    QJsonObject payload{{"clearKey", true}};
    setBusy(true, "正在清除已保存密钥…");
    auto *reply = m_network->put(
        jsonRequest(m_backendUrl + "/api/v1/providers/" + m_selectedId),
        QJsonDocument(payload).toJson(QJsonDocument::Compact));
    connect(reply, &QNetworkReply::finished, this, [this, reply] {
        reply->deleteLater();
        const auto body = reply->readAll();
        setBusy(false);
        if (reply->error() != QNetworkReply::NoError) {
            showStatus("清除失败：" + extractErrorMessage(reply, body), true);
            return;
        }
        const auto doc = QJsonDocument::fromJson(body);
        if (doc.isObject()) applySnapshot(doc.object());
        showStatus("已清除该供应商的本地密钥。", false);
    });
}

void ProviderDialog::testConnection() {
    if (m_selectedId.isEmpty()) return;
    QJsonObject payload{
        {"providerId", m_selectedId},
        {"baseUrl", m_endpointEdit->text().trimmed()},
        {"model", m_modelCombo->currentText().trimmed()},
        {"thinking", m_thinkingCombo->currentData().toString().isEmpty() ? QStringLiteral("off") : m_thinkingCombo->currentData().toString()},
    };
    const auto rawKey = m_apiKeyEdit->text();
    if (!rawKey.trimmed().isEmpty()) payload["apiKey"] = rawKey;

    setBusy(true, "正在测试模型连通性…");
    auto *reply = m_network->post(
        jsonRequest(m_backendUrl + "/api/v1/providers/test"),
        QJsonDocument(payload).toJson(QJsonDocument::Compact));
    connect(reply, &QNetworkReply::finished, this, [this, reply] {
        reply->deleteLater();
        const auto body = reply->readAll();
        setBusy(false);
        if (reply->error() != QNetworkReply::NoError) {
            showStatus("测试请求失败：" + extractErrorMessage(reply, body), true);
            return;
        }
        const auto doc = QJsonDocument::fromJson(body);
        const auto obj = doc.object();
        const bool ok = obj.value("ok").toBool();
        const auto msg = obj.value("message").toString();
        const auto models = obj.value("availableModels").toArray();
        if (!models.isEmpty()) {
            const auto currentText = m_modelCombo->currentText();
            for (const auto &m : models) {
                const auto mid = m.toString();
                if (!mid.isEmpty() && m_modelCombo->findText(mid) < 0) m_modelCombo->addItem(mid);
            }
            m_modelCombo->setEditText(currentText);
        }
        showStatus(msg.isEmpty() ? (ok ? "连接正常" : "连接失败") : msg, !ok);
    });
}

void ProviderDialog::openKeyUrl() {
    const auto url = currentProviderObject().value("keyUrl").toString();
    if (!url.isEmpty()) QDesktopServices::openUrl(QUrl(url));
}
