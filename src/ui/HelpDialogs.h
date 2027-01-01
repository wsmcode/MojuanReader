#pragma once

class AppSettings;
class QWidget;

// 第 21 步：首次使用引导（可交互分步 Wizard）与快捷键一览弹窗。
// 两者都复用 PaperDialog，跟随纸白 / 暖纸 / 夜墨与高对比度主题。
namespace HelpDialogs {

void showOnboarding(QWidget *parent, AppSettings *settings);
void showShortcutHelp(QWidget *parent);

} // namespace HelpDialogs
