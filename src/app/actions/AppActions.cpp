#include "AppActions.h"

#include "ActionManager.h"

#include <QCoreApplication>

namespace destiny::ui {

namespace {
QString tr(const char* text)
{
    return QCoreApplication::translate("AppActions", text);
}
} // namespace

void registerAppActions(ActionManager& m)
{
    using namespace action_ids;
    using K = QKeySequence;

    // --- File ---------------------------------------------------------------
    m.add({FileNew, tr("新規プロジェクト(&N)"), {K(QStringLiteral("Ctrl+N"))}, IconId::New, {}, {}});
    m.add({FileOpen, tr("開く(&O)..."), {K(QStringLiteral("Ctrl+O"))}, IconId::Open, {}, {}});
    m.add({FileSave, tr("保存(&S)"), {K(QStringLiteral("Ctrl+S"))}, IconId::Save, {}, {}});
    m.add({FileSaveAs, tr("名前を付けて保存(&A)..."), {K(QStringLiteral("Ctrl+Shift+S"))}, std::nullopt, {}, {}});
    m.add({FileExport, tr("動画を書き出し(&E)..."), {K(QStringLiteral("Ctrl+E"))}, IconId::Export,
           tr("タイムラインを MP4（H.264 / AAC）で書き出します"), {}});
    m.add({FileSettings, tr("プロジェクト設定(&T)..."), {K(QStringLiteral("Ctrl+Shift+P"))}, std::nullopt,
           tr("解像度・フレームレートを設定します"), {}});
    // QKeySequence::Quit is empty on Windows, so Ctrl+Q is set explicitly.
    m.add({FileQuit, tr("終了(&X)"), {K(QStringLiteral("Ctrl+Q"))}, std::nullopt, {}, {}});

    // --- Edit ---------------------------------------------------------------
    m.add({EditPreferences, tr("環境設定(&O)..."), {K(QStringLiteral("Ctrl+,"))}, std::nullopt,
           tr("自動保存・バックアップ・ショートカットを設定します"), {}});
    m.add({EditUndo, tr("元に戻す(&U)"), {K(QStringLiteral("Ctrl+Z"))}, IconId::Undo, {}, {}});
    m.add({EditRedo, tr("やり直し(&R)"), {K(QStringLiteral("Ctrl+Y")), K(QStringLiteral("Ctrl+Shift+Z"))},
           IconId::Redo, {}, {}});
    m.add({EditCut, tr("切り取り(&T)"), {K(QStringLiteral("Ctrl+X"))}, std::nullopt, {}, {}});
    m.add({EditCopy, tr("コピー(&C)"), {K(QStringLiteral("Ctrl+C"))}, std::nullopt, {}, {}});
    m.add({EditPaste, tr("貼り付け(&P)"), {K(QStringLiteral("Ctrl+V"))}, std::nullopt, {}, {}});
    m.add({EditDelete, tr("削除(&D)"), {K(QKeySequence::Delete)}, std::nullopt, {}, {}});
    m.add({EditSplit, tr("再生ヘッド位置で分割(&L)"), {K(QStringLiteral("S"))}, IconId::Split,
           tr("選択中のクリップを再生ヘッドの位置で2つに分けます"), {}});

    // --- Media / Timeline ---------------------------------------------------
    m.add({MediaImport, tr("素材を読み込み(&I)..."), {K(QStringLiteral("Ctrl+I"))}, IconId::Import, {}, {}});
    m.add({TimelineZoomIn, tr("タイムラインを拡大"), {K(QStringLiteral("="))}, IconId::ZoomIn, {}, {}});
    m.add({TimelineZoomOut, tr("タイムラインを縮小"), {K(QStringLiteral("-"))}, IconId::ZoomOut, {}, {}});
    m.add({TimelineSnap, tr("スナップ"), {K(QStringLiteral("N"))}, IconId::Snap,
           tr("クリップの端や再生ヘッドに吸着させます"), {}, true});

    // --- Playback -----------------------------------------------------------
    m.add({PlaybackPlayPause, tr("再生 / 一時停止"), {K(QStringLiteral("Space"))}, IconId::Play, {}, {}});
    m.add({PlaybackStop, tr("停止"), {K(QStringLiteral("Ctrl+."))}, IconId::Stop,
           tr("停止して再生開始位置に戻ります"), {}});
    m.add({PlaybackPrevFrame, tr("前のフレーム"), {K(QStringLiteral("Left"))}, IconId::StepBack, {}, {}});
    m.add({PlaybackNextFrame, tr("次のフレーム"), {K(QStringLiteral("Right"))}, IconId::StepForward, {}, {}});

    // --- Keyframes (AviUtl: P adds a 中間点; After Effects: J / K) ----------
    m.add({KeyframeAdd, tr("中間点を追加（位置のキーフレーム）"), {K(QStringLiteral("P"))}, std::nullopt,
           tr("選択中のオブジェクトの、再生ヘッドの位置に位置のキーフレームを追加します"), {}});
    m.add({KeyframePrev, tr("前のキーフレームへ"), {K(QStringLiteral("J"))}, std::nullopt,
           tr("選択中のオブジェクトの前のキーフレームへ再生ヘッドを移します"), {}});
    m.add({KeyframeNext, tr("次のキーフレームへ"), {K(QStringLiteral("K"))}, std::nullopt,
           tr("選択中のオブジェクトの次のキーフレームへ再生ヘッドを移します"), {}});

    // --- View / Help --------------------------------------------------------
    m.add({ViewResetLayout, tr("レイアウトを初期状態に戻す"), {}, std::nullopt, {}, {}});
    m.add({HelpAbout, tr("バージョン情報(&A)"), {}, IconId::Info, {}, {}});
    m.add({HelpLicenses, tr("ライセンス情報(&L)..."), {}, std::nullopt, tr("使用しているソフトウェアのライセンス"), {}});
    m.add({HelpLogFolder, tr("ログフォルダを開く"), {}, std::nullopt, tr("不具合の報告に使うログファイルの場所を開きます"), {}});

}

} // namespace destiny::ui
