#ifndef MAINWINDOW_H
#define MAINWINDOW_H

#include <QMainWindow>
#include <QProcess>
#include <QTimer>
#include <QLabel>
#include <QSettings>
#include <QAudioOutput>
#include <deque>
extern "C" {
#include <libavformat/avformat.h>
#include <libavcodec/avcodec.h>
#include <libswscale/swscale.h>
#include <libswresample/swresample.h>
#include <libavutil/imgutils.h>
}

QT_BEGIN_NAMESPACE
namespace Ui { class MainWindow; }
QT_END_NAMESPACE

class QSlider;
class QPushButton;
class QComboBox;
class QLineEdit;

class MainWindow : public QMainWindow {
    Q_OBJECT

public:
    explicit MainWindow(QWidget *parent = nullptr);
    ~MainWindow() override;

protected:
    void keyPressEvent(QKeyEvent *event) override;
    void keyReleaseEvent(QKeyEvent *event) override;

private slots:
    void openFile();
    void togglePlay();
    void positionChanged(int position);
    void durationChanged(qint64 duration);
    void seek(int seconds);
    void setPlaybackRate(int index);
    void createTrimStart();
    void createTrimEnd();
    void saveTrimmedSegment();
    void setVolume(int value);
    void jumpToFrame();
    void stepForward();
    void stepBackward();

private:
    void stepFrame(bool forward);
    bool loadVideoFile(const QString &file);
    void closeMedia();
    bool readNextFrame();

    QLabel *videoLabel;
    QPushButton *playButton;
    QPushButton *openButton;
    QPushButton *stepBackButton;
    QPushButton *stepFwdButton;
    QPushButton *setStartButton;
    QPushButton *setEndButton;
    QPushButton *trimButton;
    QSlider *positionSlider;
    QSlider *volumeSlider;
    QLabel *timeLabel;
    QLabel *frameRateLabel;
    QLabel *frameCountLabel;
    QLineEdit *frameInput;
    QPushButton *gotoFrameButton;

    QComboBox *speedCombo;
    qint64 trimStartFrame;
    qint64 trimEndFrame;
    QString currentFile;

    QTimer *playTimer;

    AVFormatContext *formatCtx;
    AVCodecContext *codecCtx;
    AVCodecContext *audioCodecCtx;
    SwrContext *audioSwrCtx;
    AVPacket *packet;
    AVFrame *frame;
    AVFrame *rgbFrame;
    AVFrame *audioFrame;
    SwsContext *swsCtx;
    int videoStreamIndex;
    int audioStreamIndex;
    double frameRate;
    qint64 durationMs;
    int durationSeconds;
    qint64 currentFrameIndex;
    qint64 currentFramePtsMs;
    qint64 totalFrameCount;
    bool isPlaying;
    bool isScrubbing;

    qint64 audioClockMs;
    bool hasBufferedVideoFrame;
    QImage bufferedVideoImage;
    qint64 bufferedVideoPtsMs;

    QAudioOutput *audioOutput;
    QIODevice *audioIODevice;
    QAudioFormat audioFormat;
    uint8_t *audioBuffer;
    int audioBufferSize;

    std::deque<QImage> reverseFrameBuffer;
    qint64 reverseBufferStartFrame;
    int maxReverseBufferFrames;

    void prepareVideoFrameFromBuffer();
    bool gotoFrame(qint64 targetFrame);
};

#endif // MAINWINDOW_H
