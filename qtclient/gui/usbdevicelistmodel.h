#ifndef USBDEVICELISTMODEL_H
#define USBDEVICELISTMODEL_H

#include <QAbstractTableModel>
#include <QObject>

#include "usbip/usbdevice.h"
#include "usbip/usbdevicelist.h"

class USBDeviceListModel : public QAbstractTableModel {
    Q_OBJECT

   public:
    // Set the selected devices by matching vendor/product/serial
    void setSelectedDevices(const QList<USBDevice> &devices);

    void setDeviceList(UsbDeviceList *list);
    virtual int rowCount(const QModelIndex &parent) const override;
    virtual int columnCount(const QModelIndex &parent) const override;
    virtual QVariant data(const QModelIndex &index, int role = Qt::DisplayRole) const override;
    virtual QVariant headerData(int section, Qt::Orientation orientation, int role = Qt::DisplayRole) const override;
    virtual bool setData(const QModelIndex &index, const QVariant &value, int role = Qt::EditRole) override;
    virtual Qt::ItemFlags flags(const QModelIndex &index) const override;
    virtual QHash<int, QByteArray> roleNames() const override { return QAbstractTableModel::roleNames(); }

    QList<USBDevice> getSelectedDevices();

    // Like getSelectedDevices(), but not filtered down to devices currently
    // present in the model. Use this to persist the user's choice across
    // application restarts: a device the user picked while it was plugged
    // in should still be "wanted" the next time the app is closed, even if
    // it happens to be unplugged at that particular moment.
    QList<USBDevice> getDesiredSelection() const { return m_desiredSelection; }

    bool selectDevice(int vendor, int product, const QString &serial);

    // Force reapplication of current desired selection (debug/helper)
    void reapplyDesiredSelection();

    // Explicitly clear all selections (preferred over passing empty list to setSelectedDevices)
    void clearSelection();

   private slots:
    void deviceListUpdated(bool success);

   private:
    QList<USBDevice> m_devices;
    QList<bool> m_selected;
    QList<USBDevice> m_desiredSelection;  // persists desired selection across device list refreshes
    UsbDeviceList *m_list;
};

#endif  // USBDEVICELISTMODEL_H
