// Ensure header is included first for class/typedefs
#include "usbdevicelistmodel.h"

#include <QDebug>
#include <QModelIndex>

namespace {

// macOS (#141): the qvd-usbipd service refuses these devices; short text for the Status column
QString denyStatus(const USBDevice &dev) {
    switch (dev.denyReason()) {
        case USBDevice::DenyReason::KeyboardOrMouse:
            return USBDeviceListModel::tr("Keyboard or mouse: not allowed");
        case USBDevice::DenyReason::NetworkAdapter:
            return USBDeviceListModel::tr("Network adapter: not allowed");
        case USBDevice::DenyReason::Internal:
            return USBDeviceListModel::tr("Built-in device: not allowed");
        case USBDevice::DenyReason::MountedVolumes:
            return USBDeviceListModel::tr("Disk in use: eject it first");
        case USBDevice::DenyReason::Other:
        case USBDevice::DenyReason::None:
            break;
    }
    return USBDeviceListModel::tr("Not allowed");
}

// ... and the explanation, as tooltip of the whole row
QString denyTooltip(const USBDevice &dev) {
    const QString admin = USBDeviceListModel::tr(
        "An administrator can allow this device by adding %1 to AllowVidPid in "
        "/Library/Preferences/com.theqvd.client.usbipd.plist.")
                              .arg(QString::asprintf("%04x:%04x", dev.vendorId(), dev.productId()));
    switch (dev.denyReason()) {
        case USBDevice::DenyReason::KeyboardOrMouse:
            return USBDeviceListModel::tr("Keyboards and mice cannot be shared: the remote desktop would receive "
                                          "everything typed or clicked with them.") +
                   "\n" + admin;
        case USBDevice::DenyReason::NetworkAdapter:
            return USBDeviceListModel::tr("Network adapters cannot be shared: the remote desktop would get direct "
                                          "access to the network this adapter is connected to.") +
                   "\n" + admin;
        case USBDevice::DenyReason::Internal:
            return USBDeviceListModel::tr("Built-in or non-removable devices of this Mac cannot be shared.") + "\n" +
                   admin;
        case USBDevice::DenyReason::MountedVolumes:
            return USBDeviceListModel::tr("This disk has volumes mounted on this Mac. Eject them in the Finder "
                                          "first: sharing a disk in use can corrupt its data.");
        case USBDevice::DenyReason::Other:
        case USBDevice::DenyReason::None:
            break;
    }
    return USBDeviceListModel::tr("The QVD USB service does not allow sharing this device.");
}

}  // namespace
void USBDeviceListModel::setSelectedDevices(const QList<USBDevice> &devices) {
    // Prevent accidental wipe: if an empty list is passed, keep current selection.
    // We only allow clearing if there was never a desired selection (first call) or caller explicitly
    // wants to clear (they should call a dedicated clear method in the future).
    if (devices.isEmpty()) {
        if (!m_desiredSelection.isEmpty()) {
            // Silent ignore (cleanup: remove noisy debug)
            return;  // keep current selection
        }
        // Fall through if no existing desired selection so initial empty call just ensures cleared state.
    }
    // Deselect all first
    m_selected.clear();
    m_selected.reserve(m_devices.size());
    for (int i = 0; i < m_devices.size(); ++i) {
        m_selected.append(false);
    }
    m_desiredSelection = devices;  // remember for future refreshes
    for (const USBDevice &dev : devices) {
        for (int i = 0; i < m_devices.size(); ++i) {
            const USBDevice &modelDev = m_devices[i];
            if (modelDev.vendorId() == dev.vendorId() && modelDev.productId() == dev.productId()) {
                if (i < m_selected.size()) {
                    m_selected[i] = true;
                    // Minimal debug retained if needed later (commented out)
                    // qDebug() << "Selected USB device (vid:pid)" << QString::number(modelDev.vendorId(),16) << ':' << QString::number(modelDev.productId(),16);
                }
            }
        }
    }
    if (!m_devices.isEmpty()) {
        emit dataChanged(this->index(0, 0), this->index(m_devices.size() - 1, 0), {Qt::CheckStateRole});
    }
}
// Helper to reapply stored desired selection without altering m_desiredSelection
void USBDeviceListModel::reapplyDesiredSelection() {
    if (m_desiredSelection.isEmpty()) return;
    setSelectedDevices(m_desiredSelection);
}

void USBDeviceListModel::clearSelection() {
    m_desiredSelection.clear();
    m_selected.clear();
    m_selected.reserve(m_devices.size());
    for (int i = 0; i < m_devices.size(); ++i) {
        m_selected.append(false);
    }
    if (!m_devices.isEmpty()) {
        emit dataChanged(index(0, 0), index(m_devices.size() - 1, 0), {Qt::CheckStateRole});
    }
}
void USBDeviceListModel::setDeviceList(UsbDeviceList *list) {
    m_list = list;
    connect(list, &UsbDeviceList::updated, this, &USBDeviceListModel::deviceListUpdated);
}

int USBDeviceListModel::rowCount(const QModelIndex &parent [[maybe_unused]]) const {
    return m_devices.length();
}

int USBDeviceListModel::columnCount(const QModelIndex &parent [[maybe_unused]]) const {
    return 5;
}

QVariant USBDeviceListModel::data(const QModelIndex &index, int role) const {
    if (!index.isValid())
        return QVariant();

    if (role == Qt::CheckStateRole && index.column() == 0) {
        bool checked = false;
        if (index.row() < m_devices.size() && m_devices[index.row()].denied()) {
            return Qt::Unchecked;  // the USB service refuses it: never shown as selected
        }
        if (index.row() < m_selected.size()) {
            checked = m_selected[index.row()];
        }
        // Fallback / dynamic check: if not marked but present in desired selection, treat as selected
        if (!checked && index.row() < m_devices.size()) {
            const USBDevice &dev = m_devices[index.row()];
            for (const auto &want : m_desiredSelection) {
                if (dev.vendorId() == want.vendorId() && dev.productId() == want.productId()) {
                    if (want.serial().isEmpty() || dev.serial().isEmpty() || dev.serial() == want.serial()) {
                        checked = true;
                        break;
                    }
                }
            }
        }
        return checked ? Qt::Checked : Qt::Unchecked;
    }

    if (role == Qt::DisplayRole || role == Qt::ToolTipRole) {
        if (index.row() < 0 || index.row() >= m_devices.size()) {
            return QVariant();
        }
        const USBDevice &dev = m_devices[index.row()];
        if (role == Qt::ToolTipRole && dev.denied()) {
            return denyTooltip(dev);
        }
        switch (index.column()) {
            case 0:
                return dev.manufacturer();
            case 1:
                return dev.product();
            case 2:
                return dev.serial();
            case 3:
                return dev.hardwareId();
            case 4:
                if (dev.denied()) {
                    return denyStatus(dev);
                }
                return dev.problemCode() == 0 ? tr("OK") : tr("Problem code: %1").arg(dev.problemCode());
            default:
                break;
        }
    }

    return QVariant();
}

QVariant USBDeviceListModel::headerData(int section, Qt::Orientation orientation, int role) const {
    if (role != Qt::DisplayRole) {
        return QVariant();
    }

    if (orientation == Qt::Horizontal) {
        switch (section) {
            case 0:
                return tr("Manufacturer");
            case 1:
                return tr("Product");
            case 2:
                return tr("Serial");
            case 3:
                return tr("Hardware ID");
            case 4:
                return tr("Status");
            default:
                return QVariant();
        }
    }

    return QVariant();
}

bool USBDeviceListModel::setData(const QModelIndex &index, const QVariant &value, int role) {
    if (!index.isValid())
        return false;

    if (role == Qt::CheckStateRole && index.column() == 0) {
        if (index.row() >= 0 && index.row() < m_selected.size()) {
            bool newState = (value == Qt::Checked);
            if (newState && index.row() < m_devices.size() && m_devices[index.row()].denied()) {
                return false;  // the USB service would refuse it anyway
            }
            m_selected[index.row()] = newState;
            const USBDevice &dev = m_devices[index.row()];
            // Keep desired selection in sync
            bool already = false;
            for (const auto &d : m_desiredSelection) {
                if (d.vendorId() == dev.vendorId() && d.productId() == dev.productId() && (d.serial().isEmpty() || dev.serial().isEmpty() || d.serial() == dev.serial())) {
                    already = true;
                    break;
                }
            }
            if (newState && !already) {
                m_desiredSelection.append(dev);
            } else if (!newState && already) {
                // remove
                for (int i = m_desiredSelection.size() - 1; i >= 0; --i) {
                    const USBDevice &d = m_desiredSelection[i];
                    if (d.vendorId() == dev.vendorId() && d.productId() == dev.productId() && (d.serial().isEmpty() || dev.serial().isEmpty() || d.serial() == dev.serial())) {
                        m_desiredSelection.removeAt(i);
                    }
                }
            }
            emit dataChanged(index, index, {Qt::CheckStateRole});
            return true;
        }
        return false;
    }

    return false;
}

Qt::ItemFlags USBDeviceListModel::flags(const QModelIndex &index [[maybe_unused]]) const {
    if (!index.isValid()) return Qt::NoItemFlags;
    Qt::ItemFlags base = Qt::ItemIsSelectable | Qt::ItemIsEnabled;
    if (index.column() == 0) base |= Qt::ItemIsUserCheckable;
    // Denied by the USB service policy (macOS): row and checkbox disabled; the tooltip says why
    if (index.row() >= 0 && index.row() < m_devices.size() && m_devices[index.row()].denied()) {
        base &= ~(Qt::ItemIsEnabled | Qt::ItemIsUserCheckable);
    }
    return base;
}

QList<USBDevice> USBDeviceListModel::getSelectedDevices() {
    // Build from desired selection to ensure persistence even if m_selected lost
    QList<USBDevice> ret;
    for (const auto &want : m_desiredSelection) {
        for (const auto &dev : m_devices) {
            if (dev.denied()) continue;  // the USB service would refuse it
            if (dev.vendorId() == want.vendorId() && dev.productId() == want.productId()) {
                if (want.serial().isEmpty() || dev.serial().isEmpty() || dev.serial() == want.serial()) {
                    ret.append(dev);
                    break;
                }
            }
        }
    }
    return ret;
}

bool USBDeviceListModel::selectDevice(int vendor, int product, const QString &serial) {
    bool found = false;

    for (int i = 0; i < m_devices.count(); i++) {
        auto d = m_devices[i];

        if (d.vendorId() == vendor && d.productId() == product && (serial.isEmpty() || d.serial() == serial)) {
            m_selected[i] = true;
            found = true;
        }
    }

    // emit dataChanged();

    return found;
}

void USBDeviceListModel::deviceListUpdated(bool success) {
    if (!success)
        return;

    beginResetModel();
    qInfo() << "Updating device list model";
    m_devices = m_list->getDevices();
    // Ensure selection vector matches device list size exactly
    m_selected.clear();
    m_selected.reserve(m_devices.size());
    for (int i = 0; i < m_devices.size(); ++i) {
        m_selected.append(false);
    }

    qInfo() << "Now got " << m_devices.count() << "devices";
    endResetModel();
    // Reapply desired selection if we have one
    if (!m_desiredSelection.isEmpty() && !m_devices.isEmpty()) {
        reapplyDesiredSelection();
    }
}
