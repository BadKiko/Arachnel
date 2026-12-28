#pragma once
#include <QObject>
#include <QString>
namespace arachnel::core {
class TorrentSession : public QObject {
 Q_OBJECT
public:
 using QObject::QObject;
 bool addJob(const QString&,const QString&,const QString&) { return false; }
 void cancel(const QString&,bool) {}
 void setPaused(const QString&,bool) {}
 void removeResumeFile(const QString&) {}
signals:
 void torrentProgress(const QString&,int,qint64,qint64,int,int,const QString&);
 void torrentFinished(const QString&,const QString&);
 void torrentFailed(const QString&,const QString&);
};
}
