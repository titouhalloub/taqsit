import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

ApplicationWindow {
    id: window
    width: 420
    height: 820
    visible: true
    title: qsTr("تقسيط")
    color: "#F5F7FA"
    LayoutMirroring.enabled: true
    LayoutMirroring.childrenInherit: true

    property string activePage: "home"
    property var beneficiaryRows: []

    function refreshBeneficiaries() {
        beneficiaryRows = backend.beneficiaries()
    }

    Component.onCompleted: refreshBeneficiaries()

    header: ToolBar {
        background: Rectangle { color: "#173B57" }
        RowLayout {
            anchors.fill: parent
            Label {
                Layout.fillWidth: true
                text: window.activePage === "beneficiaries" ? "المستفيدون" : "تقسيط"
                color: "white"
                font.pixelSize: 21
                font.bold: true
                horizontalAlignment: Text.AlignRight
                Layout.rightMargin: 18
            }
        }
    }

    StackLayout {
        anchors.fill: parent
        currentIndex: window.activePage === "beneficiaries" ? 1 : 0

        Flickable {
            clip: true
            contentHeight: homeColumn.implicitHeight + 36
            ColumnLayout {
                id: homeColumn
                width: parent.width - 32
                x: 16
                y: 18
                spacing: 16

                Label {
                    text: "مرحباً بك"
                    font.pixelSize: 25
                    font.bold: true
                    color: "#173B57"
                }
                Label {
                    text: "إدارة البيع بالتقسيط والتحصيل"
                    color: "#617486"
                    font.pixelSize: 14
                }
                Rectangle {
                    Layout.fillWidth: true
                    radius: 18
                    color: "#173B57"
                    implicitHeight: 142
                    Column {
                        anchors.fill: parent
                        anchors.margins: 18
                        spacing: 8
                        Label { text: "المستفيدون النشطون"; color: "#D8E6EF"; font.pixelSize: 14 }
                        Label { text: backend.activeBeneficiaryCount.toString(); color: "white"; font.pixelSize: 34; font.bold: true }
                        Label { text: "تُعرض الأرصدة بعد ربط لوحة المؤشرات بخدمات التقارير"; color: "#D8E6EF"; font.pixelSize: 11; wrapMode: Text.WordWrap }
                    }
                }
                Label {
                    text: "الوصول السريع"
                    font.pixelSize: 18
                    font.bold: true
                    color: "#173B57"
                }
                Button {
                    Layout.fillWidth: true
                    text: "إدارة المستفيدين"
                    onClicked: { window.activePage = "beneficiaries"; refreshBeneficiaries() }
                }
                Rectangle {
                    Layout.fillWidth: true
                    radius: 14
                    color: "white"
                    border.color: "#E2E8EF"
                    implicitHeight: 90
                    Column {
                        anchors.fill: parent
                        anchors.margins: 14
                        spacing: 5
                        Label { text: "نسخة الهاتف"; font.bold: true; color: "#173B57" }
                        Label { text: "تعمل محلياً دون اتصال، وبياناتك محفوظة على الجهاز."; color: "#617486"; wrapMode: Text.WordWrap; width: parent.width }
                    }
                }
            }
        }

        ColumnLayout {
            spacing: 0
            RowLayout {
                Layout.fillWidth: true
                Layout.margins: 16
                Label { text: "قائمة المستفيدين"; font.pixelSize: 18; font.bold: true; color: "#173B57"; Layout.fillWidth: true }
                Button { text: "إضافة"; onClicked: addDialog.open() }
            }
            ListView {
                id: beneficiaryList
                Layout.fillWidth: true
                Layout.fillHeight: true
                Layout.leftMargin: 16
                Layout.rightMargin: 16
                spacing: 10
                model: window.beneficiaryRows
                delegate: Rectangle {
                    required property var modelData
                    width: beneficiaryList.width
                    height: 82
                    radius: 12
                    color: "white"
                    border.color: "#E2E8EF"
                    Column {
                        anchors.fill: parent
                        anchors.margins: 12
                        spacing: 5
                        Label { text: modelData.name; font.bold: true; color: "#173B57"; width: parent.width; elide: Text.ElideRight }
                        Label { text: modelData.number + "  •  " + (modelData.phone || "دون رقم هاتف"); color: "#617486"; font.pixelSize: 12 }
                    }
                }
                Label {
                    anchors.centerIn: parent
                    visible: beneficiaryList.count === 0
                    text: "لا يوجد مستفيدون بعد"
                    color: "#617486"
                }
            }
        }
    }

    footer: ToolBar {
        id: nav
        background: Rectangle { color: "white"; border.color: "#E2E8EF" }
        RowLayout {
            anchors.fill: parent
            ToolButton {
                Layout.fillWidth: true
                text: "الرئيسية"
                checked: window.activePage === "home"
                onClicked: window.activePage = "home"
            }
            ToolButton {
                Layout.fillWidth: true
                text: "المستفيدون"
                checked: window.activePage === "beneficiaries"
                onClicked: { window.activePage = "beneficiaries"; refreshBeneficiaries() }
            }
            ToolButton {
                Layout.fillWidth: true
                text: "العقود"
                enabled: false
            }
            ToolButton {
                Layout.fillWidth: true
                text: "التحصيل"
                enabled: false
            }
        }
    }

    Dialog {
        id: addDialog
        modal: true
        title: "مستفيد جديد"
        standardButtons: Dialog.Save | Dialog.Cancel
        x: (window.width - width) / 2
        y: (window.height - height) / 2
        width: Math.min(window.width - 32, 380)
        onAccepted: {
            const result = backend.createBeneficiary(nameField.text, phoneField.text, addressField.text)
            if (result.ok) {
                nameField.text = ""
                phoneField.text = ""
                addressField.text = ""
                refreshBeneficiaries()
            } else {
                errorLabel.text = result.error
                addDialog.open()
            }
        }
        contentItem: ColumnLayout {
            TextField { id: nameField; Layout.fillWidth: true; placeholderText: "الاسم الكامل" }
            TextField { id: phoneField; Layout.fillWidth: true; placeholderText: "رقم الهاتف" }
            TextField { id: addressField; Layout.fillWidth: true; placeholderText: "العنوان" }
            Label { id: errorLabel; Layout.fillWidth: true; color: "#B42318"; wrapMode: Text.WordWrap }
        }
    }
}
