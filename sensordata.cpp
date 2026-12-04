#include "sensordata.h"

#include <opencv2/imgproc.hpp>

int SensorData::cameraChannels(const QString& pixelFormat)
{
    if (pixelFormat == "bgr8" || pixelFormat == "rgb8")
        return 3;
    if (pixelFormat == "mono8" || pixelFormat == "gray8" || pixelFormat == "bayer_rggb8"
        || pixelFormat == "bayer_bggr8" || pixelFormat == "bayer_grbg8" || pixelFormat == "bayer_gbrg8")
        return 1;
    return 0;
}

QImage SensorData::cameraImage(const uchar* data, int width, int height, const QString& pixelFormat, QString& error)
{
    error.clear();
    const int channels = cameraChannels(pixelFormat);
    if (channels == 0) {
        error = QStringLiteral("지원하지 않는 Image 픽셀 형식: %1").arg(pixelFormat);
        return {};
    }
    try {
        const cv::Mat raw(height, width, channels == 3 ? CV_8UC3 : CV_8UC1, const_cast<uchar*>(data));
        cv::Mat rgb;
        if (pixelFormat == "bgr8")
            cv::cvtColor(raw, rgb, cv::COLOR_BGR2RGB);
        else if (pixelFormat == "rgb8")
            rgb = raw;
        else if (pixelFormat == "mono8" || pixelFormat == "gray8")
            cv::cvtColor(raw, rgb, cv::COLOR_GRAY2RGB);
        else if (pixelFormat == "bayer_rggb8")
            cv::cvtColor(raw, rgb, cv::COLOR_BayerBG2RGB);
        else if (pixelFormat == "bayer_bggr8")
            cv::cvtColor(raw, rgb, cv::COLOR_BayerRG2RGB);
        else if (pixelFormat == "bayer_grbg8")
            cv::cvtColor(raw, rgb, cv::COLOR_BayerGB2RGB);
        else
            cv::cvtColor(raw, rgb, cv::COLOR_BayerGR2RGB); // bayer_gbrg8
        return QImage(rgb.data, rgb.cols, rgb.rows, int(rgb.step), QImage::Format_RGB888).copy();
    } catch (const cv::Exception& exception) {
        error = QString::fromUtf8(exception.what());
        return {};
    }
}
