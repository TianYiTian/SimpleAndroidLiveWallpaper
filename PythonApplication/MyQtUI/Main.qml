/*
 * Main.qml - LiveWallpaperEditor 主窗口
 *
 * 目标：
 * - 主界面横向三等分：左侧预览、中间图层管理、右侧图层属性编辑。
 * - 三个区域拆分为独立 QML 文件，避免单文件膨胀。
 * - 通过 Python 侧 EditorState(QObject) 作为单一状态源完成跨面板通信。
 */

import QtQuick
import QtQuick.Controls
import QtQuick.Dialogs
import QtQuick.Layouts

import "panes"

ApplicationWindow {
    id: mainWindow

    width: Screen.width * 0.5
    height: Screen.height * 0.8
    visible: true
    title: "LiveWallpaperEditor"

    function resolveLocalPath(value) {
        if (!value) {
            return "";
        }
        if (typeof value === "string") {
            if (value.startsWith("file://")) {
                return value.replace(/^file:\/\//, "");
            }
            return value;
        }
        if (value.toLocalFile) {
            return value.toLocalFile();
        }
        if (value.toString) {
            const text = value.toString();
            if (text.startsWith("file://")) {
                return text.replace(/^file:\/\//, "");
            }
            return text;
        }
        return "";
    }

    menuBar: MenuBar {
        Menu {
            title: "文件"

            MenuItem {
                text: "打开"
                onTriggered: {
                    openLwpDialog.open();
                }
            }

            MenuItem {
                text: "保存"
                onTriggered: {
                    saveLwpDialog.open();
                }
            }
        }

        Menu {
            title: "视图"

            MenuItem {
                text: "重置预览（占位）"
                onTriggered: {
                    if (editorState) {
                        editorState.resetPreview();
                    }
                }
            }


            MenuItem {
                text: "显示预览窗口"
                checkable: true
                checked: backend ? backend.previewWindowVisible : true

                onTriggered: {
                    if (backend) {
                        backend.setPreviewWindowVisible(checked);
                    }
                }
            }
        }
    }

    contentData: SplitView {
        id: rootSplit

        anchors.fill: parent
        anchors.margins: 10
        orientation: Qt.Horizontal

        LayerManagerPane {
            SplitView.preferredWidth: mainWindow.width / 2
            appState: editorState
        }

        LayerInspectorPane {
            SplitView.preferredWidth: mainWindow.width / 2
            appState: editorState
        }
    }

    CustomMessageDialog {
        id: customMessageDialog

        anchors.centerIn: parent
    }

    FileDialog {
        id: openLwpDialog

        title: "打开 .lwp 文件"
        nameFilters: ["LiveWallpaper (*.lwp)"]

        onAccepted: {
            const path = resolveLocalPath(selectedFile);
            if (!path || !editorState) {
                return;
            }
            const error = editorState.loadLwp(path);
            if (error) {
                customMessageDialog.messageText = error;
                customMessageDialog.open();
            }
        }
    }

    FileDialog {
        id: saveLwpDialog

        title: "保存 .lwp 文件"
        fileMode: FileDialog.SaveFile
        nameFilters: ["LiveWallpaper (*.lwp)"]

        onAccepted: {
            let path = resolveLocalPath(selectedFile);
            if (!path || !editorState) {
                return;
            }
            if (!path.endsWith(".lwp")) {
                path = path + ".lwp";
            }
            const error = editorState.saveLwp(path);
            if (error) {
                customMessageDialog.messageText = error;
                customMessageDialog.open();
            }
        }
    }

    Connections {
        target: backend

        function onTriggerMessageDialog(message) {
            customMessageDialog.messageText = message;
            customMessageDialog.open();
        }
    }
}
