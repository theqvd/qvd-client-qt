#include "qvdchecklistview.h"
#include <QProcessEnvironment>
#include <QSettings>
#include <QtDebug>

QString sKey= "envvar";
auto env = QProcessEnvironment::systemEnvironment();

QVDListModel::QVDListModel(QObject *parent):
    QStringListModel(parent){
}

QVDListModel::QVDListModel(const QStringList &strings, QObject *parent):
    QStringListModel(strings, parent){
}

Qt::ItemFlags QVDListModel::flags (const QModelIndex & index) const {
    Qt::ItemFlags defaultFlags = QStringListModel::flags(index);
    if (index.isValid()){
        return defaultFlags | Qt::ItemIsUserCheckable;
    }
    return defaultFlags;
}

QVariant QVDListModel::data(const QModelIndex &index, int role) const {
    if (!index.isValid())
        return QVariant();
    if(role == Qt::CheckStateRole)
        return checkedItems.contains(index) ?
                    Qt::Checked : Qt::Unchecked;
    return QStringListModel::data(index, role);
}

bool QVDListModel::setData(const QModelIndex &index, const QVariant &value, int role){
    if(!index.isValid() || role != Qt::CheckStateRole)
        return false;
    if(value == Qt::Checked)
        checkedItems.insert(index);
    else
        checkedItems.remove(index);
    emit dataChanged(index, index);
    emit qvd_saveParameters();
    return true;
}

void QVDListModel::qvd_saveParameters(){
    QString sAuth, sText = "";
    QStringList list;
    int p=0;
    QString lEnvVar = "";
    foreach(QPersistentModelIndex index, checkedItems){
        lEnvVar = lEnvVar.trimmed() + " " + index.data().toString();
    }
    list = lEnvVar.trimmed().split(" ");
    QStringListIterator e(list);
    // Local static (constructed on first call, i.e. well after main() has
    // set the org/app identity) instead of a file-scope global that used to
    // hardcode "Qindel"/"QVD Client" (qvd-client-qt#79 Bug 3) AND was built
    // at static-init time, before QCoreApplication::setOrganizationName()
    // ever ran -- a default-constructed QSettings there would have frozen
    // in an empty org/app identity instead of just the wrong literal name.
    static QSettings settings;
    settings.beginGroup("Params");
    settings.beginWriteArray("QVDEnvVar");
    while (e.hasNext()) {
        settings.setArrayIndex(p);
        settings.setValue(sKey, e.next());
        p++;
    }
    settings.endArray();
    settings.endGroup();
}
