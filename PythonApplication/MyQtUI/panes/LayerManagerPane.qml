/*
 * LayerManagerPane.qml - 中间图层管理面板
 *
 * 功能：
 * - 显示图层列表（默认按 baseZ 从大到小排序）
 * - 添加/删除图层
 * - 支持多选：选中多少，预览展示多少
 * - 维护“主选中图层”：用于右侧属性编辑
 *
 * 说明：
 * - 为避免 ListView.currentIndex 的绑定被用户点击打断，这里采用“信号驱动同步”。
 */

import QtQuick
import QtQuick.Controls
import QtQuick.Dialogs
import QtQuick.Layouts

Frame {
    id: root

    property var appState
    property bool syncingSelection: false
    property bool bitmapDownloadPending: false
    property string bitmapErrorMessage: ""
    property string pendingBitmapNameHint: ""
    property int bitmapNameMaxStem: 12

    padding: 10

    function syncSelectionFromState() {
        if (!root.appState) {
            layerList.currentIndex = -1;
            return;
        }

        root.syncingSelection = true;
        layerList.currentIndex = root.appState.selectedLayerIndex;
        root.syncingSelection = false;
    }

    function _truncateFileName(text, fallbackName) {
        let raw = String(text || "").trim();
        if (!raw) {
            raw = fallbackName;
        }
        raw = raw.split("?")[0];
        raw = raw.split("#")[0];
        raw = raw.replace(/\\/g, "/");
        let name = raw.split("/").pop();
        if (!name) {
            name = fallbackName;
        }
        let suffix = "";
        let stem = name;
        const dotIndex = name.lastIndexOf(".");
        if (dotIndex > 0 && dotIndex < name.length - 1) {
            stem = name.slice(0, dotIndex);
            suffix = name.slice(dotIndex);
        }
        if (!suffix) {
            suffix = ".png";
        }
        const maxStem = Math.max(0, root.bitmapNameMaxStem);
        if (maxStem > 0 && stem.length > maxStem) {
            stem = stem.slice(-maxStem);
        }
        return stem + suffix;
    }

    function _ensureFileName(nameText, fallbackName) {
        return _truncateFileName(nameText, fallbackName);
    }

    function _extractFileName(text, fallbackName) {
        return _truncateFileName(text, fallbackName);
    }

    function addBitmapLayerWithSource(path, displayName) {
        if (!root.appState) {
            return;
        }
        if (!path || String(path).trim().length === 0) {
            return;
        }

        const layerId = root.appState.addLayer("Bitmap");
        if (layerId < 0) {
            return;
        }

        const name = _ensureFileName(displayName, "Bitmap.png");
        root.appState.updateSelectedLayer({
            "name": name,
            "bitmap_source": {
                "kind": "MEMORY",
                "value": path
            }
        });
    }

    function showBitmapError(message) {
        const text = String(message || "").trim();
        if (!text) {
            return;
        }
        root.bitmapErrorMessage = text;
        bitmapErrorDialog.open();
    }

    Component.onCompleted: syncSelectionFromState()

    ColumnLayout {
        anchors.fill: parent
        spacing: 10

        RowLayout {
            Layout.fillWidth: true

            Label {
                Layout.fillWidth: true
                font.bold: true
                text: "图层"
            }

            ComboBox {
                id: layerTypeCombo

                Layout.preferredWidth: 140
                model: ["Bitmap", "Rain", "Lightning"]
            }

            Button {
                enabled: root.appState !== null && root.appState !== undefined
                text: "添加"
                onClicked: {
                    if (!root.appState) {
                        return;
                    }
                    if (layerTypeCombo.currentText === "Bitmap") {
                        bitmapSourceDialog.open();
                        return;
                    }
                    root.appState.addLayer(layerTypeCombo.currentText);
                }
            }

            Button {
                enabled: root.appState !== null && root.appState !== undefined && root.appState.selectedLayerIndex >= 0
                text: "删除"
                onClicked: {
                    if (!root.appState) {
                        return;
                    }
                    root.appState.removeSelectedLayer();
                }
            }
        }

        Rectangle {
            Layout.fillWidth: true
            Layout.preferredHeight: 28
            color: "#1B1E24"
            radius: 6

            RowLayout {
                anchors.fill: parent
                anchors.leftMargin: 8
                anchors.rightMargin: 8
                spacing: 10

                Label {
                    Layout.preferredWidth: 26
                    text: "选"
                    color: "#AEB4BE"
                }

                Label {
                    Layout.fillWidth: true
                    text: "名称"
                    color: "#AEB4BE"
                    elide: Text.ElideRight
                }

                Label {
                    Layout.preferredWidth: 90
                    text: "类型"
                    color: "#AEB4BE"
                    elide: Text.ElideRight
                }

                Label {
                    Layout.preferredWidth: 70
                    text: "baseZ"
                    color: "#AEB4BE"
                    horizontalAlignment: Text.AlignRight
                }

                Label {
                    Layout.preferredWidth: 52
                    text: "可见"
                    color: "#AEB4BE"
                    horizontalAlignment: Text.AlignHCenter
                }
            }
        }

        ListView {
            id: layerList

            Layout.fillWidth: true
            Layout.fillHeight: true

            clip: true
            model: root.appState ? root.appState.layerModel : null
            spacing: 4

            onCurrentIndexChanged: {
                if (root.syncingSelection) {
                    return;
                }
                if (!root.appState) {
                    return;
                }
                root.appState.selectLayerByIndex(currentIndex);
            }

            delegate: Rectangle {
                id: rowRoot

                required property int layerId
                required property string name
                required property string type
                required property var baseZ
                required property bool layerVisible

                width: ListView.view.width
                height: 36
                radius: 6

                color: ListView.isCurrentItem ? "#2A2F3A" : "#161A20"

                border.width: 1
                border.color: ListView.isCurrentItem ? "#5A78FF" : "#242A33"

                RowLayout {
                    anchors.fill: parent
                    anchors.leftMargin: 8
                    anchors.rightMargin: 8
                    spacing: 10

                    CheckBox {
                        id: selectBox

                        property bool syncingChecked: false

                        Layout.preferredWidth: 26
                        checked: false

                        function syncFromState() {
                            selectBox.syncingChecked = true;
                            selectBox.checked = root.appState && root.appState.selectedLayerIds.indexOf(rowRoot.layerId) >= 0;
                            selectBox.syncingChecked = false;
                        }

                        Component.onCompleted: syncFromState()

                        onToggled: {
                            if (selectBox.syncingChecked) {
                                return;
                            }
                            if (!root.appState) {
                                return;
                            }

                            root.appState.toggleLayerSelectionById(rowRoot.layerId, checked);

                            // 勾选后把该行设为主选中，方便右侧直接编辑。
                            if (checked) {
                                layerList.currentIndex = root.appState.rowForLayerId(rowRoot.layerId);
                            }
                        }

                        Connections {
                            target: root.appState
                            enabled: root.appState !== null && root.appState !== undefined

                            function onSelectedLayerIdsChanged() {
                                selectBox.syncFromState();
                            }

                            function onLayersChanged() {
                                selectBox.syncFromState();
                            }
                        }
                    }

                    Label {
                        Layout.fillWidth: true
                        text: rowRoot.name
                        elide: Text.ElideRight
                        color: "#E6E6E6"
                    }

                    Label {
                        Layout.preferredWidth: 90
                        text: rowRoot.type
                        elide: Text.ElideRight
                        color: "#C9CED8"
                    }

                    Label {
                        Layout.preferredWidth: 70
                        text: String(rowRoot.baseZ)
                        horizontalAlignment: Text.AlignRight
                        color: "#C9CED8"
                    }

                    Label {
                        Layout.preferredWidth: 52
                        text: rowRoot.layerVisible ? "是" : "否"
                        horizontalAlignment: Text.AlignHCenter
                        color: rowRoot.layerVisible ? "#8FE388" : "#E38F8F"
                    }
                }

                MouseArea {
                    anchors.fill: parent

                    onPressed: function(mouse) {
                        // 让复选框区域的点击交给 CheckBox 处理，否则会导致“勾选无效”。
                        const p = rowRoot.mapToItem(selectBox, mouse.x, mouse.y);
                        const inSelectBox = p.x >= 0 && p.x <= selectBox.width && p.y >= 0 && p.y <= selectBox.height;
                        if (inSelectBox) {
                            mouse.accepted = false;
                            return;
                        }
                        mouse.accepted = true;
                    }

                    onClicked: {
                        if (!root.appState) {
                            return;
                        }

                        layerList.currentIndex = root.appState.rowForLayerId(rowRoot.layerId);

                        // 点击行默认加入多选集合（符合“选中多少就展示多少”的直觉）。
                        root.appState.toggleLayerSelectionById(rowRoot.layerId, true);
                    }
                }
            }

            ScrollBar.vertical: ScrollBar {}
        }
    }

    Connections {
        target: root.appState
        enabled: root.appState !== null && root.appState !== undefined

        function onSelectedLayerIndexChanged() {
            root.syncSelectionFromState();
        }

        function onLayersChanged() {
            root.syncSelectionFromState();
        }
    }

    Connections {
        target: root.appState
        enabled: root.appState !== null && root.appState !== undefined

        function onBitmapDownloadFinished(success, savedPath, message) {
            root.bitmapDownloadPending = false;
            if (!success) {
                showBitmapError(message || "下载失败，请检查链接。");
                return;
            }
            if (!savedPath) {
                showBitmapError("下载完成但未获取到图片键。");
                return;
            }
            const nameHint = root.pendingBitmapNameHint || _extractFileName(savedPath, "Bitmap.png");
            addBitmapLayerWithSource(savedPath, nameHint);
            root.pendingBitmapNameHint = "";
        }
    }

    function _resolveLocalPath(value) {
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

    Dialog {
        id: bitmapSourceDialog

        modal: true
        title: "选择Bitmap来源"
        standardButtons: Dialog.Cancel
        padding: 12
        implicitWidth: 360

        contentItem: ColumnLayout {
            spacing: 12
            implicitWidth: 320

            Label {
                Layout.fillWidth: true
                text: "请选择图片来源："
                wrapMode: Text.Wrap
            }

            Button {
                Layout.fillWidth: true
                text: "本地图片"
                onClicked: {
                    bitmapSourceDialog.close();
                    bitmapFileDialog.open();
                }
            }

            Button {
                Layout.fillWidth: true
                text: "从网络下载"
                onClicked: {
                    bitmapSourceDialog.close();
                    bitmapDownloadDialog.open();
                }
            }
        }
    }

    FileDialog {
        id: bitmapFileDialog

        title: "选择图片"
        nameFilters: ["图片文件 (*.png *.jpg *.jpeg *.bmp *.gif *.webp)"]

        onAccepted: {
            let localPath = _resolveLocalPath(selectedFile);
            if (!localPath && selectedFiles && selectedFiles.length > 0) {
                localPath = _resolveLocalPath(selectedFiles[0]);
            }
            if (!root.appState) {
                return;
            }
            if (!localPath) {
                showBitmapError("未选择有效的本地图片。");
                return;
            }
            const memoryKey = root.appState.importBitmapFromLocal(localPath);
            if (!memoryKey) {
                showBitmapError("导入图片失败，请确认文件格式或路径。");
                return;
            }
            const nameHint = _extractFileName(localPath, "Bitmap.png");
            addBitmapLayerWithSource(memoryKey, nameHint);
        }
    }

    Dialog {
        id: bitmapDownloadDialog

        modal: true
        title: "从网络下载图片"
        standardButtons: Dialog.Ok | Dialog.Cancel
        padding: 12
        implicitWidth: 420

        contentItem: ColumnLayout {
            spacing: 10
            implicitWidth: 380

            Label {
                Layout.fillWidth: true
                text: "请输入图片链接（http/https）："
                wrapMode: Text.Wrap
            }

            TextField {
                id: bitmapUrlField

                Layout.fillWidth: true
                placeholderText: "https://example.com/image.png"
            }
        }

        onAccepted: {
            if (!root.appState) {
                return;
            }
            const url = String(bitmapUrlField.text).trim();
            if (!url) {
                showBitmapError("请输入有效的图片链接。");
                return;
            }
            if (root.bitmapDownloadPending) {
                showBitmapError("已有下载任务进行中，请稍后再试。");
                return;
            }
            root.bitmapDownloadPending = true;
            root.pendingBitmapNameHint = _extractFileName(url, "Bitmap.png");
            root.appState.requestBitmapDownload(url);
            bitmapUrlField.text = "";
        }
    }

    Dialog {
        id: bitmapErrorDialog

        modal: true
        title: "提示"
        standardButtons: Dialog.Ok

        ColumnLayout {
            spacing: 8
            width: 320

            Label {
                Layout.fillWidth: true
                text: root.bitmapErrorMessage
                wrapMode: Text.Wrap
            }
        }
    }
}
