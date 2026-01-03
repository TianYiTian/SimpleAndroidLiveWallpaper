/*
 * LayerInspectorPane.qml - 右侧图层属性编辑面板
 *
 * 说明：
 * - 支持通用字段 + 按图层类型的参数编辑。
 * - 支持多选时，仍以“主选中图层”为编辑对象。
 * - 为避免 TextField/Switch 的绑定在用户交互后失效，这里采用“信号驱动同步”。
 * - 当前表单为手写字段，后续可扩展为动态表单。
 */

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

Frame {
    id: root

    property var appState
    property bool syncingFields: false

    // baseZ 可视范围与渲染端裁剪面保持一致。
    readonly property real baseZMin: -20.0
    readonly property real baseZMax: -0.1

    padding: 10

    function _textOrEmpty(value) {
        if (value === undefined || value === null) {
            return "";
        }
        return String(value);
    }

    function _setText(field, value) {
        if (field.activeFocus) {
            return;
        }
        field.text = _textOrEmpty(value);
    }

    function _setChecked(control, value) {
        control.checked = !!value;
    }

    function _parseNumber(text) {
        const v = Number(text);
        return isNaN(v) ? null : v;
    }

    function _isBaseZInRange(text) {
        const v = Number(text);
        return !isNaN(v) && v >= root.baseZMin && v <= root.baseZMax;
    }

    function _syncColorFields(rField, gField, bField, colorValue, defaultColor) {
        const color = (colorValue && colorValue.length >= 3) ? colorValue : defaultColor;
        if (!rField.activeFocus) {
            rField.text = _textOrEmpty(color[0]);
        }
        if (!gField.activeFocus) {
            gField.text = _textOrEmpty(color[1]);
        }
        if (!bField.activeFocus) {
            bField.text = _textOrEmpty(color[2]);
        }
    }

    function _clearTextFields(fields) {
        for (let i = 0; i < fields.length; i += 1) {
            const field = fields[i];
            if (!field.activeFocus) {
                field.text = "";
            }
        }
    }

    function syncFieldsFromState() {
        root.syncingFields = true;

        if (!root.appState || !root.appState.selectedLayer) {
            _clearTextFields([
                nameField,
                baseZField,
                parallaxField,
                rotationField,
                bitmapLeftField,
                bitmapRightField,
                bitmapBottomField,
                bitmapTopField,
                bitmapEdgeThresholdField,
                bitmapEdgeGlowIntensityField,
                bitmapFrameWidthField,
                bitmapFrameGlowIntensityField,
                bitmapFrameColorRField,
                bitmapFrameColorGField,
                bitmapFrameColorBField,
                lightningIntensityField,
                lightningFrequencyField,
                lightningTrunkWidthField,
                lightningBranchProbabilityField,
                lightningGlowIntensityField,
                lightningTurbulenceStrengthField,
                lightningBranchWidthScaleField,
                lightningTrunkLengthScaleField,
                lightningColorRField,
                lightningColorGField,
                lightningColorBField,
                lightningGlowColorRField,
                lightningGlowColorGField,
                lightningGlowColorBField,
                rainMaxDropsField,
                rainRadiusMinField,
                rainRadiusMaxField,
                rainSpeedMinField,
                rainSpeedMaxField,
                rainEdgeSoftnessField,
                rainRenderScaleField,
                rainStretchFactorField,
                rainTailAlphaField
            ]);
            _setChecked(visibleSwitch, false);
            _setChecked(bitmapEdgeGlowSwitch, false);
            _setChecked(bitmapHighlightFrameSwitch, false);
            _setChecked(bitmapFrameOutsideSwitch, false);
            bitmapEdgeModeCombo.currentIndex = 0;
            root.syncingFields = false;
            return;
        }

        const layer = root.appState.selectedLayer;

        _setText(nameField, layer.name);
        _setText(baseZField, layer.base_z);
        _setText(parallaxField, layer.parallax_factor);
        _setText(rotationField, layer.rotation_factor);
        _setChecked(visibleSwitch, layer.visible);

        _setText(bitmapLeftField, layer.left);
        _setText(bitmapRightField, layer.right);
        _setText(bitmapBottomField, layer.bottom);
        _setText(bitmapTopField, layer.top);
        _setChecked(bitmapEdgeGlowSwitch, layer.enable_edge_glow);
        _setText(bitmapEdgeThresholdField, layer.edge_threshold);
        _setText(bitmapEdgeGlowIntensityField, layer.edge_glow_intensity);
        _setChecked(bitmapHighlightFrameSwitch, layer.highlight_frame);
        _setText(bitmapFrameWidthField, layer.frame_width);
        _setText(bitmapFrameGlowIntensityField, layer.frame_glow_intensity);
        _setChecked(bitmapFrameOutsideSwitch, layer.frame_outside);
        _syncColorFields(
            bitmapFrameColorRField,
            bitmapFrameColorGField,
            bitmapFrameColorBField,
            layer.frame_color,
            [1.0, 1.0, 1.0]
        );

        const edgeModeValue = String(layer.edge_mode || "").toUpperCase();
        bitmapEdgeModeCombo.currentIndex = edgeModeValue === "SIMPLE" ? 0 : 1;

        _setText(lightningIntensityField, layer.intensity);
        _setText(lightningFrequencyField, layer.frequency);
        _setText(lightningTrunkWidthField, layer.trunk_width);
        _setText(lightningBranchProbabilityField, layer.branch_probability);
        _setText(lightningGlowIntensityField, layer.glow_intensity);
        _setText(lightningTurbulenceStrengthField, layer.turbulence_strength);
        _setText(lightningBranchWidthScaleField, layer.branch_width_scale);
        _setText(lightningTrunkLengthScaleField, layer.trunk_length_scale);
        _syncColorFields(
            lightningColorRField,
            lightningColorGField,
            lightningColorBField,
            layer.lightning_color,
            [0.7, 0.9, 1.0]
        );
        _syncColorFields(
            lightningGlowColorRField,
            lightningGlowColorGField,
            lightningGlowColorBField,
            layer.glow_color,
            [1.0, 1.0, 1.0]
        );

        const radiusRange = layer.radius_range_px || [];
        _setText(rainMaxDropsField, layer.max_drops);
        _setText(rainRadiusMinField, radiusRange.length >= 2 ? radiusRange[0] : "");
        _setText(rainRadiusMaxField, radiusRange.length >= 2 ? radiusRange[1] : "");

        const speedRange = layer.speed_range_px || [];
        _setText(rainSpeedMinField, speedRange.length >= 2 ? speedRange[0] : "");
        _setText(rainSpeedMaxField, speedRange.length >= 2 ? speedRange[1] : "");

        _setText(rainEdgeSoftnessField, layer.edge_softness);
        _setText(rainRenderScaleField, layer.render_scale);
        _setText(rainStretchFactorField, layer.stretch_factor);
        _setText(rainTailAlphaField, layer.tail_alpha);

        root.syncingFields = false;
    }

    Component.onCompleted: syncFieldsFromState()

    ColumnLayout {
        anchors.fill: parent
        spacing: 10

        RowLayout {
            Layout.fillWidth: true

            Label {
                Layout.fillWidth: true
                font.bold: true
                text: "属性"
            }
        }

        Rectangle {
            Layout.fillWidth: true
            Layout.preferredHeight: 1
            color: "#30343B"
        }

        Label {
            Layout.fillWidth: true
            wrapMode: Text.WordWrap
            color: "#AEB4BE"
            visible: root.appState && root.appState.selectedLayerCount > 1
            text: root.appState ? ("当前为多选（" + root.appState.selectedLayerCount + " 个），右侧编辑主选中图层") : ""
        }

        ScrollView {
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true

            ColumnLayout {
                width: parent.width
                spacing: 12

                Label {
                    Layout.fillWidth: true
                    wrapMode: Text.WordWrap
                    text: root.appState && root.appState.selectedLayer ?
                        ("ID：" + root.appState.selectedLayer.id + "\n类型：" + root.appState.selectedLayer.type) :
                        "未选择图层"
                }

                Label {
                    Layout.fillWidth: true
                    font.bold: true
                    text: "通用"
                }

                RowLayout {
                    Layout.fillWidth: true

                    Label {
                        Layout.preferredWidth: 90
                        text: "名称"
                    }

                    TextField {
                        id: nameField

                        Layout.fillWidth: true
                        enabled: root.appState && root.appState.selectedLayer

                        onEditingFinished: {
                            if (!root.appState || !root.appState.selectedLayer) {
                                return;
                            }
                            root.appState.updateSelectedLayer({"name": text});
                        }
                    }
                }

                RowLayout {
                    Layout.fillWidth: true

                    Label {
                        Layout.preferredWidth: 90
                        text: "可见"
                    }

                    Switch {
                        id: visibleSwitch

                        enabled: root.appState && root.appState.selectedLayer

                        onToggled: {
                            if (root.syncingFields) {
                                return;
                            }
                            if (!root.appState || !root.appState.selectedLayer) {
                                return;
                            }
                            root.appState.updateSelectedLayer({"visible": checked});
                        }
                    }
                }

                RowLayout {
                    Layout.fillWidth: true

                    Label {
                        Layout.preferredWidth: 90
                        text: "baseZ"
                    }

                    TextField {
                        id: baseZField

                        Layout.fillWidth: true
                        enabled: root.appState && root.appState.selectedLayer
                        inputMethodHints: Qt.ImhFormattedNumbersOnly
                        placeholderText: "范围：" + root.baseZMin + " ~ " + root.baseZMax

                        onEditingFinished: {
                            if (root.syncingFields) {
                                return;
                            }
                            if (!root.appState || !root.appState.selectedLayer) {
                                return;
                            }

                            const v = _parseNumber(text);
                            if (v === null) {
                                root.syncFieldsFromState();
                                return;
                            }
                            const clamped = Math.max(root.baseZMin, Math.min(root.baseZMax, v));
                            if (clamped !== v) {
                                baseZField.text = _textOrEmpty(clamped);
                            }
                            root.appState.updateSelectedLayer({"base_z": clamped});
                        }
                    }
                }

                Label {
                    Layout.fillWidth: true
                    Layout.leftMargin: 90
                    wrapMode: Text.WordWrap
                    color: "#D18F2C"
                    visible: baseZField.text.trim() !== "" && !_isBaseZInRange(baseZField.text)
                    text: "超出范围，将在失去焦点时自动修正为 " + root.baseZMin + " ~ " + root.baseZMax
                }

                RowLayout {
                    Layout.fillWidth: true
                    visible: root.appState && root.appState.selectedLayer &&
                        String(root.appState.selectedLayer.type).toLowerCase() !== "lightning" &&
                        String(root.appState.selectedLayer.type).toLowerCase() !== "rain"

                    Label {
                        Layout.preferredWidth: 90
                        text: "视差系数"
                    }

                    TextField {
                        id: parallaxField

                        Layout.fillWidth: true
                        enabled: root.appState && root.appState.selectedLayer
                        inputMethodHints: Qt.ImhFormattedNumbersOnly

                        onEditingFinished: {
                            if (root.syncingFields) {
                                return;
                            }
                            if (!root.appState || !root.appState.selectedLayer) {
                                return;
                            }

                            const v = _parseNumber(text);
                            if (v === null) {
                                root.syncFieldsFromState();
                                return;
                            }
                            root.appState.updateSelectedLayer({"parallax_factor": v});
                        }
                    }
                }

                RowLayout {
                    Layout.fillWidth: true
                    visible: root.appState && root.appState.selectedLayer &&
                        String(root.appState.selectedLayer.type).toLowerCase() !== "lightning" &&
                        String(root.appState.selectedLayer.type).toLowerCase() !== "rain"

                    Label {
                        Layout.preferredWidth: 90
                        text: "旋转系数"
                    }

                    TextField {
                        id: rotationField

                        Layout.fillWidth: true
                        enabled: root.appState && root.appState.selectedLayer
                        inputMethodHints: Qt.ImhFormattedNumbersOnly

                        onEditingFinished: {
                            if (root.syncingFields) {
                                return;
                            }
                            if (!root.appState || !root.appState.selectedLayer) {
                                return;
                            }

                            const v = _parseNumber(text);
                            if (v === null) {
                                root.syncFieldsFromState();
                                return;
                            }
                            root.appState.updateSelectedLayer({"rotation_factor": v});
                        }
                    }
                }

                Rectangle {
                    Layout.fillWidth: true
                    Layout.preferredHeight: 1
                    color: "#2A2F36"
                }

                ColumnLayout {
                    Layout.fillWidth: true
                    visible: root.appState && root.appState.selectedLayer &&
                        String(root.appState.selectedLayer.type).toLowerCase() === "bitmap"
                    spacing: 10

                    Label {
                        Layout.fillWidth: true
                        font.bold: true
                        text: "Bitmap"
                    }

                    RowLayout {
                        Layout.fillWidth: true

                        Label {
                            Layout.preferredWidth: 90
                            text: "左/右"
                        }

                        TextField {
                            id: bitmapLeftField

                            Layout.fillWidth: true
                            enabled: root.appState && root.appState.selectedLayer
                            placeholderText: "left"
                            inputMethodHints: Qt.ImhFormattedNumbersOnly

                            onEditingFinished: {
                                if (root.syncingFields) {
                                    return;
                                }
                                const v = _parseNumber(text);
                                const rightV = _parseNumber(bitmapRightField.text);
                                if (v === null || rightV === null) {
                                    root.syncFieldsFromState();
                                    return;
                                }
                                root.appState.updateSelectedLayer({"left": v, "right": rightV});
                            }
                        }

                        TextField {
                            id: bitmapRightField

                            Layout.fillWidth: true
                            enabled: root.appState && root.appState.selectedLayer
                            placeholderText: "right"
                            inputMethodHints: Qt.ImhFormattedNumbersOnly

                            onEditingFinished: {
                                if (root.syncingFields) {
                                    return;
                                }
                                const leftV = _parseNumber(bitmapLeftField.text);
                                const v = _parseNumber(text);
                                if (leftV === null || v === null) {
                                    root.syncFieldsFromState();
                                    return;
                                }
                                root.appState.updateSelectedLayer({"left": leftV, "right": v});
                            }
                        }
                    }

                    RowLayout {
                        Layout.fillWidth: true

                        Label {
                            Layout.preferredWidth: 90
                            text: "下/上"
                        }

                        TextField {
                            id: bitmapBottomField

                            Layout.fillWidth: true
                            enabled: root.appState && root.appState.selectedLayer
                            placeholderText: "bottom"
                            inputMethodHints: Qt.ImhFormattedNumbersOnly

                            onEditingFinished: {
                                if (root.syncingFields) {
                                    return;
                                }
                                const v = _parseNumber(text);
                                const topV = _parseNumber(bitmapTopField.text);
                                if (v === null || topV === null) {
                                    root.syncFieldsFromState();
                                    return;
                                }
                                root.appState.updateSelectedLayer({"bottom": v, "top": topV});
                            }
                        }

                        TextField {
                            id: bitmapTopField

                            Layout.fillWidth: true
                            enabled: root.appState && root.appState.selectedLayer
                            placeholderText: "top"
                            inputMethodHints: Qt.ImhFormattedNumbersOnly

                            onEditingFinished: {
                                if (root.syncingFields) {
                                    return;
                                }
                                const bottomV = _parseNumber(bitmapBottomField.text);
                                const v = _parseNumber(text);
                                if (bottomV === null || v === null) {
                                    root.syncFieldsFromState();
                                    return;
                                }
                                root.appState.updateSelectedLayer({"bottom": bottomV, "top": v});
                            }
                        }
                    }

                    RowLayout {
                        Layout.fillWidth: true

                        Label {
                            Layout.preferredWidth: 90
                            text: "边缘辉光"
                        }

                        Switch {
                            id: bitmapEdgeGlowSwitch

                            enabled: root.appState && root.appState.selectedLayer

                            onToggled: {
                                if (root.syncingFields) {
                                    return;
                                }
                                root.appState.updateSelectedLayer({"enable_edge_glow": checked});
                            }
                        }
                    }

                    RowLayout {
                        Layout.fillWidth: true

                        Label {
                            Layout.preferredWidth: 90
                            text: "边缘模式"
                        }

                        ComboBox {
                            id: bitmapEdgeModeCombo

                            Layout.fillWidth: true
                            enabled: root.appState && root.appState.selectedLayer
                            model: ["SIMPLE", "DETAILED"]

                            onActivated: {
                                if (root.syncingFields) {
                                    return;
                                }
                                root.appState.updateSelectedLayer({"edge_mode": currentText});
                            }
                        }
                    }

                    RowLayout {
                        Layout.fillWidth: true

                        Label {
                            Layout.preferredWidth: 90
                            text: "边缘阈值"
                        }

                        TextField {
                            id: bitmapEdgeThresholdField

                            Layout.fillWidth: true
                            enabled: root.appState && root.appState.selectedLayer
                            inputMethodHints: Qt.ImhFormattedNumbersOnly

                            onEditingFinished: {
                                if (root.syncingFields) {
                                    return;
                                }
                                const v = _parseNumber(text);
                                if (v === null) {
                                    root.syncFieldsFromState();
                                    return;
                                }
                                root.appState.updateSelectedLayer({"edge_threshold": v});
                            }
                        }
                    }

                    RowLayout {
                        Layout.fillWidth: true

                        Label {
                            Layout.preferredWidth: 90
                            text: "辉光强度"
                        }

                        TextField {
                            id: bitmapEdgeGlowIntensityField

                            Layout.fillWidth: true
                            enabled: root.appState && root.appState.selectedLayer
                            inputMethodHints: Qt.ImhFormattedNumbersOnly

                            onEditingFinished: {
                                if (root.syncingFields) {
                                    return;
                                }
                                const v = _parseNumber(text);
                                if (v === null) {
                                    root.syncFieldsFromState();
                                    return;
                                }
                                root.appState.updateSelectedLayer({"edge_glow_intensity": v});
                            }
                        }
                    }

                    RowLayout {
                        Layout.fillWidth: true

                        Label {
                            Layout.preferredWidth: 90
                            text: "边框高亮"
                        }

                        Switch {
                            id: bitmapHighlightFrameSwitch

                            enabled: root.appState && root.appState.selectedLayer

                            onToggled: {
                                if (root.syncingFields) {
                                    return;
                                }
                                root.appState.updateSelectedLayer({"highlight_frame": checked});
                            }
                        }
                    }

                    RowLayout {
                        Layout.fillWidth: true

                        Label {
                            Layout.preferredWidth: 90
                            text: "边框宽度"
                        }

                        TextField {
                            id: bitmapFrameWidthField

                            Layout.fillWidth: true
                            enabled: root.appState && root.appState.selectedLayer
                            inputMethodHints: Qt.ImhFormattedNumbersOnly

                            onEditingFinished: {
                                if (root.syncingFields) {
                                    return;
                                }
                                const v = _parseNumber(text);
                                if (v === null) {
                                    root.syncFieldsFromState();
                                    return;
                                }
                                root.appState.updateSelectedLayer({"frame_width": v});
                            }
                        }
                    }

                    RowLayout {
                        Layout.fillWidth: true

                        Label {
                            Layout.preferredWidth: 90
                            text: "边框强度"
                        }

                        TextField {
                            id: bitmapFrameGlowIntensityField

                            Layout.fillWidth: true
                            enabled: root.appState && root.appState.selectedLayer
                            inputMethodHints: Qt.ImhFormattedNumbersOnly

                            onEditingFinished: {
                                if (root.syncingFields) {
                                    return;
                                }
                                const v = _parseNumber(text);
                                if (v === null) {
                                    root.syncFieldsFromState();
                                    return;
                                }
                                root.appState.updateSelectedLayer({"frame_glow_intensity": v});
                            }
                        }
                    }

                    RowLayout {
                        Layout.fillWidth: true

                        Label {
                            Layout.preferredWidth: 90
                            text: "边框外侧"
                        }

                        Switch {
                            id: bitmapFrameOutsideSwitch

                            enabled: root.appState && root.appState.selectedLayer

                            onToggled: {
                                if (root.syncingFields) {
                                    return;
                                }
                                root.appState.updateSelectedLayer({"frame_outside": checked});
                            }
                        }
                    }

                    RowLayout {
                        Layout.fillWidth: true

                        Label {
                            Layout.preferredWidth: 90
                            text: "边框颜色"
                        }

                        TextField {
                            id: bitmapFrameColorRField

                            Layout.fillWidth: true
                            enabled: root.appState && root.appState.selectedLayer
                            placeholderText: "R"
                            inputMethodHints: Qt.ImhFormattedNumbersOnly

                            onEditingFinished: {
                                if (root.syncingFields) {
                                    return;
                                }
                                const r = _parseNumber(bitmapFrameColorRField.text);
                                const g = _parseNumber(bitmapFrameColorGField.text);
                                const b = _parseNumber(bitmapFrameColorBField.text);
                                if (r === null || g === null || b === null) {
                                    root.syncFieldsFromState();
                                    return;
                                }
                                root.appState.updateSelectedLayer({"frame_color": [r, g, b]});
                            }
                        }

                        TextField {
                            id: bitmapFrameColorGField

                            Layout.fillWidth: true
                            enabled: root.appState && root.appState.selectedLayer
                            placeholderText: "G"
                            inputMethodHints: Qt.ImhFormattedNumbersOnly

                            onEditingFinished: {
                                if (root.syncingFields) {
                                    return;
                                }
                                const r = _parseNumber(bitmapFrameColorRField.text);
                                const g = _parseNumber(bitmapFrameColorGField.text);
                                const b = _parseNumber(bitmapFrameColorBField.text);
                                if (r === null || g === null || b === null) {
                                    root.syncFieldsFromState();
                                    return;
                                }
                                root.appState.updateSelectedLayer({"frame_color": [r, g, b]});
                            }
                        }

                        TextField {
                            id: bitmapFrameColorBField

                            Layout.fillWidth: true
                            enabled: root.appState && root.appState.selectedLayer
                            placeholderText: "B"
                            inputMethodHints: Qt.ImhFormattedNumbersOnly

                            onEditingFinished: {
                                if (root.syncingFields) {
                                    return;
                                }
                                const r = _parseNumber(bitmapFrameColorRField.text);
                                const g = _parseNumber(bitmapFrameColorGField.text);
                                const b = _parseNumber(bitmapFrameColorBField.text);
                                if (r === null || g === null || b === null) {
                                    root.syncFieldsFromState();
                                    return;
                                }
                                root.appState.updateSelectedLayer({"frame_color": [r, g, b]});
                            }
                        }
                    }
                }

                Rectangle {
                    Layout.fillWidth: true
                    Layout.preferredHeight: 1
                    color: "#2A2F36"
                    visible: root.appState && root.appState.selectedLayer &&
                        String(root.appState.selectedLayer.type).toLowerCase() === "lightning"
                }

                ColumnLayout {
                    Layout.fillWidth: true
                    visible: root.appState && root.appState.selectedLayer &&
                        String(root.appState.selectedLayer.type).toLowerCase() === "lightning"
                    spacing: 10

                    Label {
                        Layout.fillWidth: true
                        font.bold: true
                        text: "Lightning"
                    }

                    RowLayout {
                        Layout.fillWidth: true

                        Label {
                            Layout.preferredWidth: 90
                            text: "数量"
                        }

                        TextField {
                            id: lightningIntensityField

                            Layout.fillWidth: true
                            enabled: root.appState && root.appState.selectedLayer
                            inputMethodHints: Qt.ImhFormattedNumbersOnly

                            onEditingFinished: {
                                if (root.syncingFields) {
                                    return;
                                }
                                const v = _parseNumber(text);
                                if (v === null) {
                                    root.syncFieldsFromState();
                                    return;
                                }
                                root.appState.updateSelectedLayer({"intensity": v});
                            }
                        }
                    }

                    RowLayout {
                        Layout.fillWidth: true

                        Label {
                            Layout.preferredWidth: 90
                            text: "频率"
                        }

                        TextField {
                            id: lightningFrequencyField

                            Layout.fillWidth: true
                            enabled: root.appState && root.appState.selectedLayer
                            inputMethodHints: Qt.ImhFormattedNumbersOnly

                            onEditingFinished: {
                                if (root.syncingFields) {
                                    return;
                                }
                                const v = _parseNumber(text);
                                if (v === null) {
                                    root.syncFieldsFromState();
                                    return;
                                }
                                root.appState.updateSelectedLayer({"frequency": v});
                            }
                        }
                    }

                    RowLayout {
                        Layout.fillWidth: true

                        Label {
                            Layout.preferredWidth: 90
                            text: "主干宽度"
                        }

                        TextField {
                            id: lightningTrunkWidthField

                            Layout.fillWidth: true
                            enabled: root.appState && root.appState.selectedLayer
                            inputMethodHints: Qt.ImhFormattedNumbersOnly

                            onEditingFinished: {
                                if (root.syncingFields) {
                                    return;
                                }
                                const v = _parseNumber(text);
                                if (v === null) {
                                    root.syncFieldsFromState();
                                    return;
                                }
                                root.appState.updateSelectedLayer({"trunk_width": v});
                            }
                        }
                    }

                    RowLayout {
                        Layout.fillWidth: true

                        Label {
                            Layout.preferredWidth: 90
                            text: "分支概率"
                        }

                        TextField {
                            id: lightningBranchProbabilityField

                            Layout.fillWidth: true
                            enabled: root.appState && root.appState.selectedLayer
                            inputMethodHints: Qt.ImhFormattedNumbersOnly

                            onEditingFinished: {
                                if (root.syncingFields) {
                                    return;
                                }
                                const v = _parseNumber(text);
                                if (v === null) {
                                    root.syncFieldsFromState();
                                    return;
                                }
                                root.appState.updateSelectedLayer({"branch_probability": v});
                            }
                        }
                    }

                    RowLayout {
                        Layout.fillWidth: true

                        Label {
                            Layout.preferredWidth: 90
                            text: "辉光强度"
                        }

                        TextField {
                            id: lightningGlowIntensityField

                            Layout.fillWidth: true
                            enabled: root.appState && root.appState.selectedLayer
                            inputMethodHints: Qt.ImhFormattedNumbersOnly

                            onEditingFinished: {
                                if (root.syncingFields) {
                                    return;
                                }
                                const v = _parseNumber(text);
                                if (v === null) {
                                    root.syncFieldsFromState();
                                    return;
                                }
                                root.appState.updateSelectedLayer({"glow_intensity": v});
                            }
                        }
                    }

                    RowLayout {
                        Layout.fillWidth: true

                        Label {
                            Layout.preferredWidth: 90
                            text: "扭曲强度"
                        }

                        TextField {
                            id: lightningTurbulenceStrengthField

                            Layout.fillWidth: true
                            enabled: root.appState && root.appState.selectedLayer
                            inputMethodHints: Qt.ImhFormattedNumbersOnly

                            onEditingFinished: {
                                if (root.syncingFields) {
                                    return;
                                }
                                const v = _parseNumber(text);
                                if (v === null) {
                                    root.syncFieldsFromState();
                                    return;
                                }
                                root.appState.updateSelectedLayer({"turbulence_strength": v});
                            }
                        }
                    }

                    RowLayout {
                        Layout.fillWidth: true

                        Label {
                            Layout.preferredWidth: 90
                            text: "分支宽度"
                        }

                        TextField {
                            id: lightningBranchWidthScaleField

                            Layout.fillWidth: true
                            enabled: root.appState && root.appState.selectedLayer
                            inputMethodHints: Qt.ImhFormattedNumbersOnly

                            onEditingFinished: {
                                if (root.syncingFields) {
                                    return;
                                }
                                const v = _parseNumber(text);
                                if (v === null) {
                                    root.syncFieldsFromState();
                                    return;
                                }
                                root.appState.updateSelectedLayer({"branch_width_scale": v});
                            }
                        }
                    }

                    RowLayout {
                        Layout.fillWidth: true

                        Label {
                            Layout.preferredWidth: 90
                            text: "主干长度"
                        }

                        TextField {
                            id: lightningTrunkLengthScaleField

                            Layout.fillWidth: true
                            enabled: root.appState && root.appState.selectedLayer
                            inputMethodHints: Qt.ImhFormattedNumbersOnly

                            onEditingFinished: {
                                if (root.syncingFields) {
                                    return;
                                }
                                const v = _parseNumber(text);
                                if (v === null) {
                                    root.syncFieldsFromState();
                                    return;
                                }
                                root.appState.updateSelectedLayer({"trunk_length_scale": v});
                            }
                        }
                    }

                    RowLayout {
                        Layout.fillWidth: true

                        Label {
                            Layout.preferredWidth: 90
                            text: "闪电颜色"
                        }

                        TextField {
                            id: lightningColorRField

                            Layout.fillWidth: true
                            enabled: root.appState && root.appState.selectedLayer
                            placeholderText: "R"
                            inputMethodHints: Qt.ImhFormattedNumbersOnly

                            onEditingFinished: {
                                if (root.syncingFields) {
                                    return;
                                }
                                const r = _parseNumber(lightningColorRField.text);
                                const g = _parseNumber(lightningColorGField.text);
                                const b = _parseNumber(lightningColorBField.text);
                                if (r === null || g === null || b === null) {
                                    root.syncFieldsFromState();
                                    return;
                                }
                                root.appState.updateSelectedLayer({"lightning_color": [r, g, b]});
                            }
                        }

                        TextField {
                            id: lightningColorGField

                            Layout.fillWidth: true
                            enabled: root.appState && root.appState.selectedLayer
                            placeholderText: "G"
                            inputMethodHints: Qt.ImhFormattedNumbersOnly

                            onEditingFinished: {
                                if (root.syncingFields) {
                                    return;
                                }
                                const r = _parseNumber(lightningColorRField.text);
                                const g = _parseNumber(lightningColorGField.text);
                                const b = _parseNumber(lightningColorBField.text);
                                if (r === null || g === null || b === null) {
                                    root.syncFieldsFromState();
                                    return;
                                }
                                root.appState.updateSelectedLayer({"lightning_color": [r, g, b]});
                            }
                        }

                        TextField {
                            id: lightningColorBField

                            Layout.fillWidth: true
                            enabled: root.appState && root.appState.selectedLayer
                            placeholderText: "B"
                            inputMethodHints: Qt.ImhFormattedNumbersOnly

                            onEditingFinished: {
                                if (root.syncingFields) {
                                    return;
                                }
                                const r = _parseNumber(lightningColorRField.text);
                                const g = _parseNumber(lightningColorGField.text);
                                const b = _parseNumber(lightningColorBField.text);
                                if (r === null || g === null || b === null) {
                                    root.syncFieldsFromState();
                                    return;
                                }
                                root.appState.updateSelectedLayer({"lightning_color": [r, g, b]});
                            }
                        }
                    }

                    RowLayout {
                        Layout.fillWidth: true

                        Label {
                            Layout.preferredWidth: 90
                            text: "辉光颜色"
                        }

                        TextField {
                            id: lightningGlowColorRField

                            Layout.fillWidth: true
                            enabled: root.appState && root.appState.selectedLayer
                            placeholderText: "R"
                            inputMethodHints: Qt.ImhFormattedNumbersOnly

                            onEditingFinished: {
                                if (root.syncingFields) {
                                    return;
                                }
                                const r = _parseNumber(lightningGlowColorRField.text);
                                const g = _parseNumber(lightningGlowColorGField.text);
                                const b = _parseNumber(lightningGlowColorBField.text);
                                if (r === null || g === null || b === null) {
                                    root.syncFieldsFromState();
                                    return;
                                }
                                root.appState.updateSelectedLayer({"glow_color": [r, g, b]});
                            }
                        }

                        TextField {
                            id: lightningGlowColorGField

                            Layout.fillWidth: true
                            enabled: root.appState && root.appState.selectedLayer
                            placeholderText: "G"
                            inputMethodHints: Qt.ImhFormattedNumbersOnly

                            onEditingFinished: {
                                if (root.syncingFields) {
                                    return;
                                }
                                const r = _parseNumber(lightningGlowColorRField.text);
                                const g = _parseNumber(lightningGlowColorGField.text);
                                const b = _parseNumber(lightningGlowColorBField.text);
                                if (r === null || g === null || b === null) {
                                    root.syncFieldsFromState();
                                    return;
                                }
                                root.appState.updateSelectedLayer({"glow_color": [r, g, b]});
                            }
                        }

                        TextField {
                            id: lightningGlowColorBField

                            Layout.fillWidth: true
                            enabled: root.appState && root.appState.selectedLayer
                            placeholderText: "B"
                            inputMethodHints: Qt.ImhFormattedNumbersOnly

                            onEditingFinished: {
                                if (root.syncingFields) {
                                    return;
                                }
                                const r = _parseNumber(lightningGlowColorRField.text);
                                const g = _parseNumber(lightningGlowColorGField.text);
                                const b = _parseNumber(lightningGlowColorBField.text);
                                if (r === null || g === null || b === null) {
                                    root.syncFieldsFromState();
                                    return;
                                }
                                root.appState.updateSelectedLayer({"glow_color": [r, g, b]});
                            }
                        }
                    }
                }

                Rectangle {
                    Layout.fillWidth: true
                    Layout.preferredHeight: 1
                    color: "#2A2F36"
                    visible: root.appState && root.appState.selectedLayer &&
                        String(root.appState.selectedLayer.type).toLowerCase() === "rain"
                }

                ColumnLayout {
                    Layout.fillWidth: true
                    visible: root.appState && root.appState.selectedLayer &&
                        String(root.appState.selectedLayer.type).toLowerCase() === "rain"
                    spacing: 10

                    Label {
                        Layout.fillWidth: true
                        font.bold: true
                        text: "Rain"
                    }

                    RowLayout {
                        Layout.fillWidth: true

                        Label {
                            Layout.preferredWidth: 90
                            text: "雨滴数量"
                        }

                        TextField {
                            id: rainMaxDropsField

                            Layout.fillWidth: true
                            enabled: root.appState && root.appState.selectedLayer
                            inputMethodHints: Qt.ImhFormattedNumbersOnly

                            onEditingFinished: {
                                if (root.syncingFields) {
                                    return;
                                }
                                const v = _parseNumber(text);
                                if (v === null) {
                                    root.syncFieldsFromState();
                                    return;
                                }
                                root.appState.updateSelectedLayer({"max_drops": v});
                            }
                        }
                    }

                    RowLayout {
                        Layout.fillWidth: true

                        Label {
                            Layout.preferredWidth: 90
                            text: "半径范围"
                        }

                        TextField {
                            id: rainRadiusMinField

                            Layout.fillWidth: true
                            enabled: root.appState && root.appState.selectedLayer
                            placeholderText: "min"
                            inputMethodHints: Qt.ImhFormattedNumbersOnly

                            onEditingFinished: {
                                if (root.syncingFields) {
                                    return;
                                }
                                const minV = _parseNumber(rainRadiusMinField.text);
                                const maxV = _parseNumber(rainRadiusMaxField.text);
                                if (minV === null || maxV === null) {
                                    root.syncFieldsFromState();
                                    return;
                                }
                                root.appState.updateSelectedLayer({"radius_range_px": [minV, maxV]});
                            }
                        }

                        TextField {
                            id: rainRadiusMaxField

                            Layout.fillWidth: true
                            enabled: root.appState && root.appState.selectedLayer
                            placeholderText: "max"
                            inputMethodHints: Qt.ImhFormattedNumbersOnly

                            onEditingFinished: {
                                if (root.syncingFields) {
                                    return;
                                }
                                const minV = _parseNumber(rainRadiusMinField.text);
                                const maxV = _parseNumber(rainRadiusMaxField.text);
                                if (minV === null || maxV === null) {
                                    root.syncFieldsFromState();
                                    return;
                                }
                                root.appState.updateSelectedLayer({"radius_range_px": [minV, maxV]});
                            }
                        }
                    }

                    RowLayout {
                        Layout.fillWidth: true

                        Label {
                            Layout.preferredWidth: 90
                            text: "速度范围"
                        }

                        TextField {
                            id: rainSpeedMinField

                            Layout.fillWidth: true
                            enabled: root.appState && root.appState.selectedLayer
                            placeholderText: "min"
                            inputMethodHints: Qt.ImhFormattedNumbersOnly

                            onEditingFinished: {
                                if (root.syncingFields) {
                                    return;
                                }
                                const minV = _parseNumber(rainSpeedMinField.text);
                                const maxV = _parseNumber(rainSpeedMaxField.text);
                                if (minV === null || maxV === null) {
                                    root.syncFieldsFromState();
                                    return;
                                }
                                root.appState.updateSelectedLayer({"speed_range_px": [minV, maxV]});
                            }
                        }

                        TextField {
                            id: rainSpeedMaxField

                            Layout.fillWidth: true
                            enabled: root.appState && root.appState.selectedLayer
                            placeholderText: "max"
                            inputMethodHints: Qt.ImhFormattedNumbersOnly

                            onEditingFinished: {
                                if (root.syncingFields) {
                                    return;
                                }
                                const minV = _parseNumber(rainSpeedMinField.text);
                                const maxV = _parseNumber(rainSpeedMaxField.text);
                                if (minV === null || maxV === null) {
                                    root.syncFieldsFromState();
                                    return;
                                }
                                root.appState.updateSelectedLayer({"speed_range_px": [minV, maxV]});
                            }
                        }
                    }

                    RowLayout {
                        Layout.fillWidth: true

                        Label {
                            Layout.preferredWidth: 90
                            text: "边缘柔和"
                        }

                        TextField {
                            id: rainEdgeSoftnessField

                            Layout.fillWidth: true
                            enabled: root.appState && root.appState.selectedLayer
                            inputMethodHints: Qt.ImhFormattedNumbersOnly

                            onEditingFinished: {
                                if (root.syncingFields) {
                                    return;
                                }
                                const v = _parseNumber(text);
                                if (v === null) {
                                    root.syncFieldsFromState();
                                    return;
                                }
                                root.appState.updateSelectedLayer({"edge_softness": v});
                            }
                        }
                    }

                    RowLayout {
                        Layout.fillWidth: true

                        Label {
                            Layout.preferredWidth: 90
                            text: "渲染比例"
                        }

                        TextField {
                            id: rainRenderScaleField

                            Layout.fillWidth: true
                            enabled: root.appState && root.appState.selectedLayer
                            inputMethodHints: Qt.ImhFormattedNumbersOnly

                            onEditingFinished: {
                                if (root.syncingFields) {
                                    return;
                                }
                                const v = _parseNumber(text);
                                if (v === null) {
                                    root.syncFieldsFromState();
                                    return;
                                }
                                root.appState.updateSelectedLayer({"render_scale": v});
                            }
                        }
                    }

                    RowLayout {
                        Layout.fillWidth: true

                        Label {
                            Layout.preferredWidth: 90
                            text: "拉伸系数"
                        }

                        TextField {
                            id: rainStretchFactorField

                            Layout.fillWidth: true
                            enabled: root.appState && root.appState.selectedLayer
                            inputMethodHints: Qt.ImhFormattedNumbersOnly

                            onEditingFinished: {
                                if (root.syncingFields) {
                                    return;
                                }
                                const v = _parseNumber(text);
                                if (v === null) {
                                    root.syncFieldsFromState();
                                    return;
                                }
                                root.appState.updateSelectedLayer({"stretch_factor": v});
                            }
                        }
                    }

                    RowLayout {
                        Layout.fillWidth: true

                        Label {
                            Layout.preferredWidth: 90
                            text: "尾迹透明"
                        }

                        TextField {
                            id: rainTailAlphaField

                            Layout.fillWidth: true
                            enabled: root.appState && root.appState.selectedLayer
                            inputMethodHints: Qt.ImhFormattedNumbersOnly

                            onEditingFinished: {
                                if (root.syncingFields) {
                                    return;
                                }
                                const v = _parseNumber(text);
                                if (v === null) {
                                    root.syncFieldsFromState();
                                    return;
                                }
                                root.appState.updateSelectedLayer({"tail_alpha": v});
                            }
                        }
                    }
                }
            }
        }

    }

    Connections {
        target: root.appState
        enabled: root.appState !== null && root.appState !== undefined

        function onSelectedLayerChanged() {
            root.syncFieldsFromState();
        }

        function onSelectedLayerIdsChanged() {
            // 多选变化时，提示文字可能需要更新
        }

        function onLayerDataChanged(layerId, keys) {
            root.syncFieldsFromState();
        }

        function onLayersChanged() {
            root.syncFieldsFromState();
        }
    }
}
