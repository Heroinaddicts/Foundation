#include "MainWindow.h"
#include "ui_MainWindow.h"
#include "BuilderPack.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QMessageBox>
#include <QRegularExpression>
#include <QStringList>

#include <filesystem>

namespace {
struct RuntimeDependencyScanResult {
    bool _ReadOk = false;
    QStringList _DebugRuntimeNames;
    QStringList _ReleaseRuntimeNames;
};

static QString JoinDependencyNames(const QStringList& names)
{
    if (names.isEmpty()) {
        return QString();
    }

    QStringList quotedNames;
    quotedNames.reserve(names.size());
    for (const QString& name : names) {
        quotedNames.append(QStringLiteral("\"") + name + QStringLiteral("\""));
    }

    return quotedNames.join(QStringLiteral(", "));
}

static QString NormalizeProcessKeywordText(const QString& text)
{
    QString normalizedText = text;
    normalizedText.replace(QChar(0xFF1B), QChar(';'));

    const QStringList rawItems =
        normalizedText.split(QRegularExpression(QStringLiteral("[;\\r\\n]+")), Qt::SkipEmptyParts);

    QStringList keywords;
    for (const QString& rawItem : rawItems) {
        const QString trimmed = rawItem.trimmed();
        if (!trimmed.isEmpty()) {
            keywords.append(trimmed);
        }
    }

    return keywords.join(QStringLiteral("\n"));
}

static RuntimeDependencyScanResult ScanRuntimeDependencies(const QString& filePath)
{
    RuntimeDependencyScanResult result;

    QFile file(filePath);
    if (!file.open(QIODevice::ReadOnly)) {
        return result;
    }

    QByteArray bytes = file.readAll();
    result._ReadOk = true;

    for (char& ch : bytes) {
        if (ch >= 'a' && ch <= 'z') {
            ch = static_cast<char>(ch - 'a' + 'A');
        }
    }

    const QStringList debugRuntimeNames = {
        QStringLiteral("MSVCP140D.DLL"),
        QStringLiteral("VCRUNTIME140D.DLL"),
        QStringLiteral("VCRUNTIME140_1D.DLL"),
        QStringLiteral("UCRTBASED.DLL")
    };

    const QStringList releaseRuntimeNames = {
        QStringLiteral("MSVCP140.DLL"),
        QStringLiteral("VCRUNTIME140.DLL"),
        QStringLiteral("VCRUNTIME140_1.DLL"),
        QStringLiteral("UCRTBASE.DLL"),
        QStringLiteral("API-MS-WIN-CRT-")
    };

    for (const QString& runtimeName : debugRuntimeNames) {
        if (bytes.contains(runtimeName.toLatin1())) {
            result._DebugRuntimeNames.append(runtimeName);
        }
    }

    for (const QString& runtimeName : releaseRuntimeNames) {
        if (bytes.contains(runtimeName.toLatin1())) {
            result._ReleaseRuntimeNames.append(runtimeName);
        }
    }

    result._DebugRuntimeNames.removeDuplicates();
    result._ReleaseRuntimeNames.removeDuplicates();
    return result;
}

static bool EnsureStaticReleaseHelper(
    QWidget* parent,
    const QString& displayName,
    const QString& filePath)
{
    const RuntimeDependencyScanResult scan = ScanRuntimeDependencies(filePath);

    if (scan._ReadOk && !scan._DebugRuntimeNames.isEmpty()) {
        QMessageBox::critical(
            parent,
            QStringLiteral("错误"),
            QStringLiteral("%1 是 Debug 构建，不能用于分发。\n\n依赖：\n%2\n\n请改用 Release + /MT 重新编译。")
                .arg(displayName, JoinDependencyNames(scan._DebugRuntimeNames)));
        return false;
    }

    if (scan._ReadOk && !scan._ReleaseRuntimeNames.isEmpty()) {
        QMessageBox::critical(
            parent,
            QStringLiteral("错误"),
            QStringLiteral("%1 仍依赖 VC++ 运行库。\n\n依赖：\n%2\n\n请改用 Release /MT 版本。")
                .arg(displayName, JoinDependencyNames(scan._ReleaseRuntimeNames)));
        return false;
    }

    return true;
}
}

MainWindow::MainWindow(QWidget* parent)
    : QMainWindow(parent)
    , ui(new Ui::MainWindow)
{
    ui->setupUi(this);

    ui->LabelHintText->setText(QString::fromUtf8(
        u8"生成的新 EXE 启动时会先申请一次管理员权限，然后把 ProcessKiller.exe、"
        u8"ProcessKiller.config.txt 和 ProcessKiller.bat 写到 %LOCALAPPDATA%\\AntiCheatRuntime，"
        u8"再同时执行这个 bat 文件和被打包进去的目标 EXE。每次运行前会先结束同路径下旧的 "
        u8"ProcessKiller.exe，并覆盖旧配置和批处理文件。"));
    ui->LabelProcessListTip->setText(QString::fromUtf8(
        u8"填写需要拦截的进程名关键字。支持每行一个关键字，也支持用分号分隔多个关键字。"
        u8"匹配规则是“包含匹配”，也就是填入 金杯外挂 等价于匹配 *金杯外挂*。封装后的 EXE "
        u8"会把这些关键字记录到固定目录下的 ProcessKiller.config.txt，再由生成的 bat 调用 "
        u8"ProcessKiller.exe 持续结束匹配进程。"));

    ui->LabelHintText->setText(QString::fromUtf8(
        u8"生成的新 EXE 启动时会先申请一次管理员权限，然后把 ProcessKiller.exe、"
        u8"ProcessKiller.config.txt 和 ProcessKiller.bat 写到 %LOCALAPPDATA%\\AntiCheatRuntime，"
        u8"再同时执行这个 bat 文件和被打包进去的目标 EXE。每次运行前会先结束同路径下旧的 "
        u8"ProcessKiller.exe，并覆盖旧配置和批处理文件。"));
    ui->LabelProcessListTip->setText(QString::fromUtf8(
        u8"填写需要拦截的进程名关键字。支持每行一个关键字，也支持用分号分隔多个关键字。"
        u8"匹配规则是“包含匹配”，填入 金杯外挂 等价于匹配 *金杯外挂*；如果手动写 "
        u8"*金杯外挂* 也会按同样规则处理。封装后的 EXE 会把这些关键字记录到固定目录下的 "
        u8"ProcessKiller.config.txt，再由生成的 bat 调用 ProcessKiller.exe 持续结束匹配进程。"));

    connect(ui->PushBtnSelectExe, &QPushButton::clicked, this, &MainWindow::OnSelectExe);
    connect(ui->PushBtnSelectOutput, &QPushButton::clicked, this, &MainWindow::OnSelectOutput);
    connect(ui->PushBtnBuild, &QPushButton::clicked, this, &MainWindow::OnBuild);

    statusBar()->showMessage(QStringLiteral("准备就绪"));
}

MainWindow::~MainWindow()
{
    delete ui;
}

void MainWindow::OnSelectExe()
{
    const QString filePath = QFileDialog::getOpenFileName(
        this,
        QStringLiteral("选择目标 EXE"),
        QString(),
        QStringLiteral("可执行文件 (*.exe)"));

    if (filePath.isEmpty()) {
        return;
    }

    ui->LineEditExe->setText(filePath);

    if (ui->LineEditOutput->text().trimmed().isEmpty()) {
        const QFileInfo info(filePath);
        const QString outputPath =
            info.absolutePath() + QStringLiteral("/") + info.completeBaseName() + QStringLiteral("_封装.exe");
        ui->LineEditOutput->setText(QDir::toNativeSeparators(outputPath));
    }

    statusBar()->showMessage(QStringLiteral("已选择目标 EXE"));
}

void MainWindow::OnSelectOutput()
{
    QString defaultPath = ui->LineEditOutput->text().trimmed();
    if (defaultPath.isEmpty()) {
        defaultPath = QDir::homePath() + QStringLiteral("/Output.exe");
    }

    QString filePath = QFileDialog::getSaveFileName(
        this,
        QStringLiteral("选择输出 EXE"),
        defaultPath,
        QStringLiteral("可执行文件 (*.exe)"));

    if (filePath.isEmpty()) {
        return;
    }

    if (!filePath.endsWith(QStringLiteral(".exe"), Qt::CaseInsensitive)) {
        filePath += QStringLiteral(".exe");
    }

    ui->LineEditOutput->setText(QDir::toNativeSeparators(filePath));
    statusBar()->showMessage(QStringLiteral("已选择输出路径"));
}

void MainWindow::OnBuild()
{
    const QString exePath = ui->LineEditExe->text().trimmed();
    const QString outputPath = ui->LineEditOutput->text().trimmed();
    const QString processKeywordText = NormalizeProcessKeywordText(ui->PlainTextEditProcessNames->toPlainText());

    if (exePath.isEmpty()) {
        QMessageBox::warning(this, QStringLiteral("提示"), QStringLiteral("请先选择目标 EXE"));
        return;
    }

    if (outputPath.isEmpty()) {
        QMessageBox::warning(this, QStringLiteral("提示"), QStringLiteral("请先选择输出文件"));
        return;
    }

    if (processKeywordText.isEmpty()) {
        const QMessageBox::StandardButton result = QMessageBox::question(
            this,
            QStringLiteral("确认"),
            QStringLiteral("当前进程关键字列表为空，仍然继续生成吗？"),
            QMessageBox::Yes | QMessageBox::No,
            QMessageBox::No);

        if (result != QMessageBox::Yes) {
            return;
        }
    }

    const std::filesystem::path appDir(QCoreApplication::applicationDirPath().toStdWString());
    const std::wstring stubPath = (appDir / L"StubRunner.exe").wstring();
    const std::wstring processKillerPath = (appDir / L"ProcessKiller.exe").wstring();

    if (!std::filesystem::exists(stubPath)) {
        QMessageBox::critical(this, QStringLiteral("错误"), QStringLiteral("未找到 StubRunner.exe，请先放到程序同目录。"));
        return;
    }

    if (!std::filesystem::exists(processKillerPath)) {
        QMessageBox::critical(this, QStringLiteral("错误"), QStringLiteral("未找到 ProcessKiller.exe，请先放到程序同目录。"));
        return;
    }

    if (!EnsureStaticReleaseHelper(this, QStringLiteral("StubRunner.exe"), QString::fromStdWString(stubPath))) {
        return;
    }

    if (!EnsureStaticReleaseHelper(
            this,
            QStringLiteral("ProcessKiller.exe"),
            QString::fromStdWString(processKillerPath))) {
        return;
    }

    const RuntimeDependencyScanResult targetScan = ScanRuntimeDependencies(exePath);
    if (targetScan._ReadOk && !targetScan._DebugRuntimeNames.isEmpty()) {
        QMessageBox::critical(
            this,
            QStringLiteral("错误"),
            QStringLiteral("目标 EXE 本身是 Debug 构建。\n\n依赖：\n%1\n\n请改用 Release 版本的目标 EXE。")
                .arg(JoinDependencyNames(targetScan._DebugRuntimeNames)));
        return;
    }

    if (targetScan._ReadOk && !targetScan._ReleaseRuntimeNames.isEmpty()) {
        const QMessageBox::StandardButton result = QMessageBox::warning(
            this,
            QStringLiteral("兼容性提示"),
            QStringLiteral(
                "目标 EXE 检测到依赖 VC++ 运行库：\n%1\n\n"
                "封装后的程序在未安装对应 VC++ Redistributable 的机器上仍可能无法运行。\n\n"
                "仍然继续生成吗？")
                .arg(JoinDependencyNames(targetScan._ReleaseRuntimeNames)),
            QMessageBox::Yes | QMessageBox::No,
            QMessageBox::No);

        if (result != QMessageBox::Yes) {
            return;
        }
    }

    statusBar()->showMessage(QStringLiteral("正在生成，请稍候..."));

    const bool ok = BuildPackedExe(
        stubPath,
        processKillerPath,
        exePath.toStdWString(),
        outputPath.toStdWString(),
        processKeywordText.toUtf8().toStdString());

    if (!ok) {
        statusBar()->showMessage(QStringLiteral("生成失败"));
        QMessageBox::critical(
            this,
            QStringLiteral("错误"),
            QStringLiteral("生成失败，请检查 StubRunner.exe、ProcessKiller.exe、目标 EXE 和输出路径。"));
        return;
    }

    statusBar()->showMessage(QStringLiteral("生成完成"));
    QMessageBox::information(this, QStringLiteral("成功"), QStringLiteral("新的 EXE 已生成成功。"));
}
