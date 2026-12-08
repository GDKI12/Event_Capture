#include "capturefiles.h"
#include "sensordata.h"

#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QSaveFile>
#include <QSet>
#include <QTemporaryDir>
#include <limits>

QString CaptureFiles::encodeClip(const QStringList& files, const QString& output, const QSize& size,
                                 const QString& pixelFormat, int fps, const std::atomic_bool& cancelled)
{
    const QString cancelledMessage = QStringLiteral("동영상 생성을 취소했습니다.");
    if (cancelled.load())
        return cancelledMessage;

    const quint64 rgbBytes = quint64(size.width()) * size.height() * 3;
    if (size.isEmpty() || rgbBytes > std::numeric_limits<int>::max())
        return QStringLiteral("동영상 프레임 크기가 잘못되었습니다.");

    QProcess encoder;
    encoder.setStandardOutputFile(QProcess::nullDevice());
    const QString dimensions = QStringLiteral("%1x%2").arg(size.width()).arg(size.height());
    encoder.start("ffmpeg", {"-nostdin", "-loglevel", "error", "-f", "rawvideo", "-pixel_format", "rgb24",
                              "-video_size", dimensions, "-framerate", QString::number(fps), "-i", "pipe:0",
                              "-an", "-c:v", "libx264", "-preset", "veryfast", "-threads", "2",
                              "-vf", "pad=ceil(iw/2)*2:ceil(ih/2)*2", "-pix_fmt", "yuv420p",
                              "-movflags", "+faststart", "-y", output});
    if (!encoder.waitForStarted(5000))
        return QStringLiteral("FFmpeg를 시작할 수 없습니다: %1").arg(encoder.errorString());

    QString error;
    for (const QString& path : files) {
        if (cancelled.load())
            break;
        const QImage image = SensorData::readRawImage(path, size, pixelFormat, error);
        if (image.isNull())
            break;

        QByteArray pixels;
        pixels.reserve(int(rgbBytes));
        for (int row = 0; row < image.height(); ++row)
            pixels.append(reinterpret_cast<const char*>(image.constScanLine(row)), image.width() * 3);

        if (encoder.write(pixels) != pixels.size()) {
            error = QStringLiteral("FFmpeg에 프레임을 전달할 수 없습니다.");
            break;
        }
        QElapsedTimer writeWait;
        writeWait.start();
        while (encoder.bytesToWrite() > 0 && encoder.state() == QProcess::Running
               && !cancelled.load() && writeWait.elapsed() < 15000) {
            if (encoder.waitForBytesWritten(100))
                writeWait.restart();
        }
        if (encoder.bytesToWrite() > 0) {
            error = QStringLiteral("FFmpeg에 프레임을 전달하는 중 오류 또는 시간 초과가 발생했습니다.");
            break;
        }
    }

    if (error.isEmpty() && !cancelled.load()) {
        encoder.closeWriteChannel();
        QElapsedTimer finishWait;
        finishWait.start();
        while (encoder.state() == QProcess::Running && !cancelled.load() && finishWait.elapsed() < 30000)
            encoder.waitForFinished(100);
        if (!cancelled.load() && encoder.state() == QProcess::NotRunning
            && encoder.exitStatus() == QProcess::NormalExit && encoder.exitCode() == 0 && QFileInfo(output).size() > 0)
            return {};
        error = QStringLiteral("FFmpeg 동영상 생성 실패");
    }
    if (encoder.state() != QProcess::NotRunning) {
        encoder.kill();
        encoder.waitForFinished(5000);
    }
    if (cancelled.load())
        return cancelledMessage;
    const QString details = QString::fromLocal8Bit(encoder.readAllStandardError()).trimmed();
    return details.isEmpty() ? error : error + QStringLiteral(" · ") + details;
}

bool CaptureFiles::isSavedScene(const QString& path, const QString& dispatchId)
{
    QFile file(QDir(path).filePath("sync.json"));
    if (!file.open(QIODevice::ReadOnly))
        return false;
    const QJsonObject manifest = QJsonDocument::fromJson(file.readAll()).object();
    return manifest.value("dispatchId").toString() == dispatchId && !manifest.value("frames").toArray().isEmpty();
}

QString CaptureFiles::saveScene(const QList<SynchronizedFrame>& frames, const QString& destination,
                                const QString& dispatchId, qint64 cameraBytes)
{
    const QFileInfo target(destination);
    if (!QDir().mkpath(target.absolutePath()))
        return QStringLiteral("저장 경로를 만들 수 없습니다: %1").arg(target.absolutePath());

    QTemporaryDir staging(QDir(target.absolutePath()).filePath(".scene-XXXXXX"));
    if (!staging.isValid())
        return staging.errorString();

    const QDir directory(staging.path());
    QSet<QString> copied;
    QJsonArray manifestFrames;
    for (const SynchronizedFrame& frame : frames) {
        QJsonObject manifestFiles;
        for (QMap<QString, QString>::const_iterator file = frame.files.cbegin(); file != frame.files.cend(); ++file) {
            const QFileInfo source(file.value());
            const QString relative = file.key() + '/' + source.fileName();
            const QString output = directory.filePath(relative);
            if (!copied.contains(relative)) {
                const qint64 size = source.size();
                if (!source.isFile() || size <= 0 || (file.key() != "lidar" && size != cameraBytes)
                    || !directory.mkpath(file.key()) || !QFile::copy(source.absoluteFilePath(), output)
                    || QFileInfo(output).size() != size || QFileInfo(source.absoluteFilePath()).size() != size)
                    return QStringLiteral("센서 파일 저장 실패: %1").arg(source.absoluteFilePath());
                copied.insert(relative);
            }
            manifestFiles.insert(file.key(), relative);
        }
        manifestFrames.append(QJsonObject{{"timestampMs", double(frame.timestamp)}, {"files", manifestFiles}});
    }

    QSaveFile manifest(directory.filePath("sync.json"));
    const QByteArray contents = QJsonDocument(QJsonObject{{"dispatchId", dispatchId}, {"frames", manifestFrames}}).toJson();
    if (!manifest.open(QIODevice::WriteOnly) || manifest.write(contents) != contents.size() || !manifest.commit())
        return QStringLiteral("동기화 목록 저장 실패: %1").arg(manifest.errorString());

    if (!QDir().rename(staging.path(), destination))
        return QStringLiteral("장면 폴더를 확정할 수 없습니다: %1").arg(destination);
    return {};
}
