/*
 * CustomMessageDialog.qml - 自定义消息对话框组件
 *
 * 文件说明：
 * 轻量级模态消息对话框组件，用于显示系统消息和错误提示。
 *
 * 属性：
 * - messageText: 对话框显示的消息文本内容
 *
 * 特点：
 * - 模态对话框，阻止背景交互
 * - 仅显示 OK 按钮
 * - 支持文本自动换行
 *
 * 使用示例：
 *   customMessageDialog.messageText = "操作成功"
 *   customMessageDialog.open()
 *
 * 作者: tyt
 */

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

Dialog {
    property alias messageText : label.text
    modal: true // 模态对话框，阻止背景交互
    standardButtons: Dialog.Ok // 只显示一个OK按钮

    onAccepted: {
        console.log("User acknowledged the message.");
    }

    Label {
        id:label
        Layout.fillWidth: true
        wrapMode: Text.Wrap
    }
}