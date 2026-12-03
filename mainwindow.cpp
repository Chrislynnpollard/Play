#include "mainwindow.h"

#include <QAction>
#include <QBoxLayout>
#include <QFileDialog>
#include <QKeyEvent>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QSlider>
#include <QComboBox>
#include <QTime>
#include <QImage>
#include <QPixmap>
#include <QAudioDeviceInfo>

namespace {
static QString formatTime(qint64 ms) {
    int seconds = static_cast<int>(ms / 1000);
    int minutes = seconds / 60;
    seconds %= 60;
    return QString::asprintf("%02d:%02d", minutes, seconds);
}
}

MainWindow::MainWindow(QWidget *parent)
    : QMainWindow(parent),
      videoLabel(new QLabel(this)),
      playButton(new QPushButton(tr("Play"), this)),
      openButton(new QPushButton(tr("Open File"), this)),
      stepBackButton(new QPushButton(tr("<< Frame"), this)),
      stepFwdButton(new QPushButton(tr("Frame >>"), this)),
      setStartButton(new QPushButton(tr("Set Trim Start"), this)),
      setEndButton(new QPushButton(tr("Set Trim End"), this)),
      trimButton(new QPushButton(tr("Save Trimmed"), this)),
      positionSlider(new QSlider(Qt::Horizontal, this)),
      volumeSlider(new QSlider(Qt::Horizontal, this)),
      timeLabel(new QLabel(tr("00:00 / 00:00"), this)),
      frameRateLabel(new QLabel(tr("FPS: 30"), this)),
      frameCountLabel(new QLabel(tr("Frame: 0"), this)),
      frameInput(new QLineEdit(this)),
      gotoFrameButton(new QPushButton(tr("Go"), this)),
      speedCombo(new QComboBox(this)),
      trimStartFrame(0),
      trimEndFrame(0),
      playTimer(new QTimer(this)),
      formatCtx(nullptr),
      codecCtx(nullptr),
      audioCodecCtx(nullptr),
      audioSwrCtx(nullptr),
      packet(nullptr),
      frame(nullptr),
      rgbFrame(nullptr),
      audioFrame(nullptr),
      swsCtx(nullptr),
      videoStreamIndex(-1),
      audioStreamIndex(-1),
      frameRate(30.0),
      durationMs(0),
      durationSeconds(0),
      currentFrameIndex(-1),
      currentFramePtsMs(0),
      totalFrameCount(0),
      isPlaying(false),
      isScrubbing(false),
      audioClockMs(0),
      hasBufferedVideoFrame(false),
      bufferedVideoPtsMs(0),
      audioOutput(nullptr),
      audioIODevice(nullptr),
      audioBuffer(nullptr),
      audioBufferSize(0),
      reverseFrameBuffer(),
      reverseBufferStartFrame(0),
      maxReverseBufferFrames(120) {

    QWidget *central = new QWidget(this);
    setCentralWidget(central);

    videoLabel->setAlignment(Qt::AlignCenter);
    videoLabel->setText(tr("No video loaded"));
    videoLabel->setMinimumSize(480, 270);

    positionSlider->setRange(0, 0);

    speedCombo->addItems({"0.25x", "0.5x", "1x", "1.5x", "2x", "4x"});
    speedCombo->setCurrentIndex(2);

    volumeSlider->setRange(0, 100);
    volumeSlider->setValue(100);

    frameInput->setPlaceholderText(tr("Frame #"));
    frameInput->setFixedWidth(80);

    auto controlsLayout = new QHBoxLayout;
    controlsLayout->addWidget(openButton);
    controlsLayout->addWidget(playButton);
    controlsLayout->addWidget(stepBackButton);
    controlsLayout->addWidget(stepFwdButton);
    controlsLayout->addWidget(frameRateLabel);
    controlsLayout->addWidget(new QLabel(tr("Speed:"), this));
    controlsLayout->addWidget(speedCombo);
    controlsLayout->addWidget(new QLabel(tr("Volume:"), this));
    controlsLayout->addWidget(volumeSlider);

    auto frameJumpLayout = new QHBoxLayout;
    frameJumpLayout->addWidget(new QLabel(tr("Frame #:"), this));
    frameJumpLayout->addWidget(frameInput);
    frameJumpLayout->addWidget(gotoFrameButton);

    auto trimLayout = new QHBoxLayout;
    trimLayout->addWidget(setStartButton);
    trimLayout->addWidget(setEndButton);
    trimLayout->addWidget(trimButton);
    trimLayout->addWidget(timeLabel);
    trimLayout->addWidget(frameCountLabel);

    auto rootLayout = new QVBoxLayout;
    rootLayout->addWidget(videoLabel, 1);
    rootLayout->addLayout(controlsLayout);
    rootLayout->addWidget(positionSlider);
    rootLayout->addLayout(frameJumpLayout);
    rootLayout->addLayout(trimLayout);

    central->setLayout(rootLayout);

    connect(openButton, &QPushButton::clicked, this, &MainWindow::openFile);
    connect(playButton, &QPushButton::clicked, this, &MainWindow::togglePlay);
    connect(stepBackButton, &QPushButton::clicked, this, &MainWindow::stepBackward);
    connect(stepFwdButton, &QPushButton::clicked, this, &MainWindow::stepForward);
    connect(speedCombo, QOverload<int>::of(&QComboBox::activated), this, &MainWindow::setPlaybackRate);
    connect(volumeSlider, &QSlider::valueChanged, this, &MainWindow::setVolume);
    connect(gotoFrameButton, &QPushButton::clicked, this, &MainWindow::jumpToFrame);
    connect(setStartButton, &QPushButton::clicked, this, &MainWindow::createTrimStart);
    connect(setEndButton, &QPushButton::clicked, this, &MainWindow::createTrimEnd);
    connect(trimButton, &QPushButton::clicked, this, &MainWindow::saveTrimmedSegment);
    connect(positionSlider, &QSlider::sliderPressed, this, [this]() {
        isScrubbing = true;
    });
    connect(positionSlider, &QSlider::sliderMoved, this, [this](int pos) {
        positionChanged(pos);
        if (isPlaying) {
            seek(pos);
        }
    });
    connect(positionSlider, &QSlider::sliderReleased, this, [this]() {
        isScrubbing = false;
        seek(positionSlider->value());
    });

    // keyboard shortcuts for frame control and playback
    stepBackButton->setShortcut(QKeySequence(Qt::Key_Left));
    stepFwdButton->setShortcut(QKeySequence(Qt::Key_Right));
    playButton->setShortcut(QKeySequence(Qt::Key_Space));

    // restore last opened file
    {
        QSettings settings("MyCompany", "VideoPlayerEditor");
        QString lastFile = settings.value("lastFile", "").toString();
        if (!lastFile.isEmpty()) {
            loadVideoFile(lastFile);
        }
    }

    connect(playTimer, &QTimer::timeout, this, [this]() {
        if (isPlaying) {
            if (hasBufferedVideoFrame) {
                prepareVideoFrameFromBuffer();
                if (!hasBufferedVideoFrame)
                    return; // consumed buffered frame, wait for next timer tick
            }
            readNextFrame();
        }
    });
}

void MainWindow::keyPressEvent(QKeyEvent *event) {
    if (event->isAutoRepeat()) {
        QMainWindow::keyPressEvent(event);
        return;
    }

    switch (event->key()) {
    case Qt::Key_Right:
        // make forward repeat behavior match holding play button speed
        stepFrame(true);
        break;
    case Qt::Key_Left:
        stepFrame(false);
        break;
    default:
        QMainWindow::keyPressEvent(event);
    }
}

void MainWindow::keyReleaseEvent(QKeyEvent *event) {
    if (event->isAutoRepeat()) {
        QMainWindow::keyReleaseEvent(event);
        return;
    }
    QMainWindow::keyReleaseEvent(event);
}

MainWindow::~MainWindow() {
    closeMedia();
}

void MainWindow::closeMedia() {
    if (playTimer->isActive())
        playTimer->stop();

    if (codecCtx) {
        avcodec_free_context(&codecCtx);
        codecCtx = nullptr;
    }
    if (formatCtx) {
        avformat_close_input(&formatCtx);
        formatCtx = nullptr;
    }
    if (packet) {
        av_packet_free(&packet);
        packet = nullptr;
    }
    if (frame) {
        av_frame_free(&frame);
        frame = nullptr;
    }
    if (rgbFrame) {
        av_frame_free(&rgbFrame);
        rgbFrame = nullptr;
    }
    if (audioFrame) {
        av_frame_free(&audioFrame);
        audioFrame = nullptr;
    }
    if (swsCtx) {
        sws_freeContext(swsCtx);
        swsCtx = nullptr;
    }
    if (audioSwrCtx) {
        swr_free(&audioSwrCtx);
        audioSwrCtx = nullptr;
    }
    if (audioOutput) {
        audioOutput->stop();
        delete audioOutput;
        audioOutput = nullptr;
        audioIODevice = nullptr;
    }
    if (audioBuffer) {
        av_free(audioBuffer);
        audioBuffer = nullptr;
        audioBufferSize = 0;
    }

    videoStreamIndex = -1;
    audioStreamIndex = -1;
    currentFrameIndex = 0;
    currentFramePtsMs = 0;
    audioClockMs = 0;
    hasBufferedVideoFrame = false;
    durationMs = 0;
    isPlaying = false;
    videoLabel->setText(tr("No video loaded"));
}

bool MainWindow::readNextFrame() {
    if (!formatCtx || !codecCtx)
        return false;

    while (true) {
        int ret = av_read_frame(formatCtx, packet);
        if (ret < 0) {
            playTimer->stop();
            isPlaying = false;
            playButton->setText(tr("Play"));
            return false;
        }

        if (audioStreamIndex >= 0 && packet->stream_index == audioStreamIndex && audioCodecCtx) {
            ret = avcodec_send_packet(audioCodecCtx, packet);
            av_packet_unref(packet);
            if (ret < 0) {
                continue;
            }
            while (avcodec_receive_frame(audioCodecCtx, audioFrame) == 0) {
                int64_t ptsMs = (audioFrame->pts >= 0)
                                    ? av_rescale_q(audioFrame->pts, formatCtx->streams[audioStreamIndex]->time_base, {1, 1000})
                                    : audioClockMs;
                audioClockMs = ptsMs;

                if (audioSwrCtx) {
                    int outSamples = swr_convert(audioSwrCtx, &audioBuffer, audioBufferSize / (audioFormat.channelCount() * (audioFormat.sampleSize() / 8)),
                                                 (const uint8_t **)audioFrame->data, audioFrame->nb_samples);
                    if (outSamples > 0 && audioIODevice) {
                        int outBytes = av_samples_get_buffer_size(nullptr, audioFormat.channelCount(), outSamples, AV_SAMPLE_FMT_S16, 1);
                        audioIODevice->write(reinterpret_cast<const char *>(audioBuffer), outBytes);
                    }
                }
            }
            continue;
        }

        if (packet->stream_index != videoStreamIndex) {
            av_packet_unref(packet);
            continue;
        }

        ret = avcodec_send_packet(codecCtx, packet);
        av_packet_unref(packet);
        if (ret < 0) {
            continue;
        }

        ret = avcodec_receive_frame(codecCtx, frame);
        if (ret == AVERROR(EAGAIN) || ret == AVERROR_EOF) {
            continue;
        }
        if (ret < 0) {
            continue;
        }

        // Lazy-create swsCtx using the actual decoded frame's format/dimensions
        if (!swsCtx) {
            AVPixelFormat srcFmt = (frame->format != AV_PIX_FMT_NONE)
                                       ? static_cast<AVPixelFormat>(frame->format)
                                       : codecCtx->pix_fmt;
            swsCtx = sws_getContext(frame->width, frame->height, srcFmt,
                                    rgbFrame->width, rgbFrame->height, AV_PIX_FMT_RGB24,
                                    SWS_BILINEAR, nullptr, nullptr, nullptr);
            if (!swsCtx)
                continue;
        }

        sws_scale(swsCtx, frame->data, frame->linesize, 0, frame->height,
                  rgbFrame->data, rgbFrame->linesize);

        QImage image(rgbFrame->data[0], rgbFrame->width, rgbFrame->height, rgbFrame->linesize[0], QImage::Format_RGB888);
        videoLabel->setPixmap(QPixmap::fromImage(image).scaled(videoLabel->size(), Qt::KeepAspectRatio, Qt::SmoothTransformation));

        qint64 ptsMs = (frame->best_effort_timestamp >= 0)
                            ? av_rescale_q(frame->best_effort_timestamp, formatCtx->streams[videoStreamIndex]->time_base, {1, 1000})
                            : currentFramePtsMs;

        currentFramePtsMs = ptsMs;
        currentFrameIndex = static_cast<qint64>(qRound((ptsMs / 1000.0) * frameRate));

        if (audioOutput && isPlaying) {
            // Audio master clock sync: display video only when video pts <= audio clock + 40ms
            if (ptsMs > audioClockMs + 40) {
                hasBufferedVideoFrame = true;
                bufferedVideoImage = image.copy();
                bufferedVideoPtsMs = ptsMs;
                return true;
            }
        }

        int currentSeconds = static_cast<int>(ptsMs / 1000);
        currentSeconds = qBound(0, currentSeconds, durationSeconds);
        positionSlider->setValue(currentSeconds);
        timeLabel->setText(formatTime(ptsMs) + " / " + formatTime(durationMs));

        // Store reverse buffer history
        QImage frameCopy = image.copy();
        if (static_cast<int>(reverseFrameBuffer.size()) >= maxReverseBufferFrames) {
            reverseFrameBuffer.pop_front();
            reverseBufferStartFrame++;
        }
        reverseFrameBuffer.push_back(frameCopy);

        qint64 displayIndex = (currentFrameIndex >= 0) ? (currentFrameIndex + 1) : 0;
        if (totalFrameCount > 0) {
            frameCountLabel->setText(tr("Frame: %1 / %2").arg(displayIndex).arg(totalFrameCount));
        } else {
            frameCountLabel->setText(tr("Frame: %1").arg(displayIndex));
        }

        return true;
    }
}

void MainWindow::prepareVideoFrameFromBuffer() {
    if (!hasBufferedVideoFrame || !isPlaying || !audioOutput)
        return;

    if (audioClockMs + 40 >= bufferedVideoPtsMs) {
        videoLabel->setPixmap(QPixmap::fromImage(bufferedVideoImage).scaled(videoLabel->size(), Qt::KeepAspectRatio, Qt::SmoothTransformation));
        currentFramePtsMs = bufferedVideoPtsMs;
        currentFrameIndex = static_cast<qint64>(qRound((bufferedVideoPtsMs / 1000.0) * frameRate));

        int currentSeconds = static_cast<int>(bufferedVideoPtsMs / 1000);
        currentSeconds = qBound(0, currentSeconds, durationSeconds);
        positionSlider->setValue(currentSeconds);
        qint64 displayIndex = (currentFrameIndex >= 0) ? (currentFrameIndex + 1) : 0;
        if (totalFrameCount > 0) {
            frameCountLabel->setText(tr("Frame: %1 / %2").arg(displayIndex).arg(totalFrameCount));
        } else {
            frameCountLabel->setText(tr("Frame: %1").arg(displayIndex));
        }

        hasBufferedVideoFrame = false;
    }
}

bool MainWindow::loadVideoFile(const QString &file) {
    if (file.isEmpty())
        return false;

    closeMedia();
    currentFile = file;

    currentFrameIndex = -1;

    if (avformat_open_input(&formatCtx, file.toLocal8Bit().constData(), nullptr, nullptr) != 0) {
        QMessageBox::critical(this, tr("Error"), tr("Cannot open file."));
        return false;
    }
    if (avformat_find_stream_info(formatCtx, nullptr) < 0) {
        QMessageBox::critical(this, tr("Error"), tr("Cannot find stream info."));
        closeMedia();
        return false;
    }

    videoStreamIndex = -1;
    audioStreamIndex = -1;
    for (unsigned int i = 0; i < formatCtx->nb_streams; ++i) {
        if (formatCtx->streams[i]->codecpar->codec_type == AVMEDIA_TYPE_VIDEO && videoStreamIndex < 0) {
            videoStreamIndex = i;
        }
        if (formatCtx->streams[i]->codecpar->codec_type == AVMEDIA_TYPE_AUDIO && audioStreamIndex < 0) {
            audioStreamIndex = i;
        }
    }
    if (videoStreamIndex < 0) {
        QMessageBox::critical(this, tr("Error"), tr("No video stream found."));
        closeMedia();
        return false;
    }

    AVCodecParameters *codecpar = formatCtx->streams[videoStreamIndex]->codecpar;
    const AVCodec *decoder = avcodec_find_decoder(codecpar->codec_id);
    if (!decoder) {
        QMessageBox::critical(this, tr("Error"), tr("No codec found for video stream."));
        closeMedia();
        return false;
    }

    codecCtx = avcodec_alloc_context3(decoder);
    if (!codecCtx) {
        QMessageBox::critical(this, tr("Error"), tr("Failed to allocate codec context."));
        closeMedia();
        return false;
    }
    if (avcodec_parameters_to_context(codecCtx, codecpar) < 0) {
        QMessageBox::critical(this, tr("Error"), tr("Failed to set codec context parameters."));
        closeMedia();
        return false;
    }
    if (avcodec_open2(codecCtx, decoder, nullptr) < 0) {
        QMessageBox::critical(this, tr("Error"), tr("Failed to open codec."));
        closeMedia();
        return false;
    }

    // Setup audio decoding if available
    if (audioStreamIndex >= 0) {
        AVCodecParameters *audioParams = formatCtx->streams[audioStreamIndex]->codecpar;
        const AVCodec *audioDecoder = avcodec_find_decoder(audioParams->codec_id);
        if (audioDecoder) {
            audioCodecCtx = avcodec_alloc_context3(audioDecoder);
            if (audioCodecCtx && avcodec_parameters_to_context(audioCodecCtx, audioParams) >= 0 && avcodec_open2(audioCodecCtx, audioDecoder, nullptr) >= 0) {
                audioFrame = av_frame_alloc();
                audioSwrCtx = swr_alloc_set_opts(nullptr,
                    av_get_default_channel_layout(audioParams->channels), AV_SAMPLE_FMT_S16, audioParams->sample_rate,
                    av_get_default_channel_layout(audioParams->channels), static_cast<AVSampleFormat>(audioParams->format), audioParams->sample_rate,
                    0, nullptr);
                if (audioSwrCtx && swr_init(audioSwrCtx) >= 0) {
                    audioFormat.setSampleRate(audioParams->sample_rate);
                    audioFormat.setChannelCount(audioParams->channels);
                    audioFormat.setSampleSize(16);
                    audioFormat.setCodec("audio/pcm");
                    audioFormat.setByteOrder(QAudioFormat::LittleEndian);
                    audioFormat.setSampleType(QAudioFormat::SignedInt);

                    if (!QAudioDeviceInfo::defaultOutputDevice().isFormatSupported(audioFormat)) {
                        qWarning("Requested audio format not supported, using nearest.");
                        audioFormat = QAudioDeviceInfo::defaultOutputDevice().nearestFormat(audioFormat);
                    }

                    audioOutput = new QAudioOutput(audioFormat, this);
                    audioIODevice = audioOutput->start();

                    audioBufferSize = av_samples_get_buffer_size(nullptr, audioFormat.channelCount(), 4096, AV_SAMPLE_FMT_S16, 1);
                    if (audioBufferSize > 0) {
                        audioBuffer = static_cast<uint8_t *>(av_malloc(audioBufferSize));
                    }
                }
            }
        }
    }

    packet = av_packet_alloc();
    frame = av_frame_alloc();
    rgbFrame = av_frame_alloc();
    if (!packet || !frame || !rgbFrame) {
        QMessageBox::critical(this, tr("Error"), tr("Failed to allocate frame/packet."));
        closeMedia();
        return false;
    }

    int w = codecCtx->width;
    int h = codecCtx->height;

    rgbFrame->format = AV_PIX_FMT_RGB24;
    rgbFrame->width  = w;
    rgbFrame->height = h;
    if (av_frame_get_buffer(rgbFrame, 0) < 0) {
        QMessageBox::critical(this, tr("Error"), tr("Failed to allocate RGB frame buffer."));
        closeMedia();
        return false;
    }
    // swsCtx is created lazily in readNextFrame() using the actual decoded frame format

    frameRate = av_q2d(formatCtx->streams[videoStreamIndex]->avg_frame_rate);
    if (frameRate <= 0.1)
        frameRate = 24.0;

    durationMs = (formatCtx->duration > 0) ? formatCtx->duration / 1000 : 0;
    durationSeconds = static_cast<int>(durationMs / 1000);
    positionSlider->setRange(0, durationSeconds);

    totalFrameCount = formatCtx->streams[videoStreamIndex]->nb_frames;
    if (totalFrameCount <= 0) {
        totalFrameCount = static_cast<qint64>(durationSeconds * frameRate);
    }

    frameCountLabel->setText(tr("Frame: 0 / %1").arg(totalFrameCount));
    timeLabel->setText(formatTime(0) + " / " + formatTime(durationMs));
    frameRateLabel->setText(tr("FPS: %1").arg(frameRate, 0, 'f', 2));
    frameCountLabel->setText(tr("Frame: 0"));

    currentFrameIndex = -1;
    totalFrameCount = static_cast<qint64>(durationSeconds * frameRate);
    if (formatCtx->streams[videoStreamIndex]->nb_frames > 0)
        totalFrameCount = formatCtx->streams[videoStreamIndex]->nb_frames;

    isPlaying = false;
    playTimer->setInterval(static_cast<int>(1000.0 / frameRate));

    videoLabel->setText("");
    videoLabel->setMinimumSize(640, 360);

    readNextFrame();

    return true;
}

void MainWindow::openFile() {
    QString file = QFileDialog::getOpenFileName(this, tr("Open Video"), QString(),
                                                tr("Video Files (*.mp4 *.mkv *.webm *.mov *.avi);;All Files (*)"));
    if (file.isEmpty())
        return;
    if (loadVideoFile(file)) {
        QSettings settings("MyCompany", "VideoPlayerEditor");
        settings.setValue("lastFile", file);
    }
}

void MainWindow::togglePlay() {
    if (!formatCtx) {
        QMessageBox::warning(this, tr("No video"), tr("Please open a video first."));
        return;
    }

    if (isPlaying) {
        playTimer->stop();
        if (audioOutput) {
            audioOutput->suspend();
        }
        playButton->setText(tr("Play"));
        isPlaying = false;
    } else {
        if (audioOutput) {
            if (audioOutput->state() == QAudio::SuspendedState) {
                audioOutput->resume();
            } else if (audioOutput->state() == QAudio::StoppedState) {
                audioOutput->start();
                audioIODevice = audioOutput->start();
            }
        }
        playTimer->start();
        playButton->setText(tr("Pause"));
        isPlaying = true;
    }
}

void MainWindow::seek(int seconds) {
    if (!formatCtx || videoStreamIndex < 0)
        return;

    bool wasPlaying = isPlaying;
    if (wasPlaying) {
        playTimer->stop();
        isPlaying = false;
        playButton->setText(tr("Play"));
    }

    if (seconds < 0)
        seconds = 0;
    if (seconds > durationSeconds)
        seconds = durationSeconds;

    qint64 targetFrame = static_cast<qint64>(seconds * frameRate);
    if (totalFrameCount > 0) {
        targetFrame = qBound<qint64>(0, targetFrame, totalFrameCount - 1);
    }

    qint64 targetMs = static_cast<qint64>((targetFrame / frameRate) * 1000.0);
    if (!gotoFrame(targetFrame)) {
        QMessageBox::warning(this, tr("Seek failed"), tr("Could not seek to requested position."));
    }

    if (audioOutput) {
        audioOutput->reset();
        audioIODevice = audioOutput->start();
        audioClockMs = targetMs;
    }

    if (wasPlaying) {
        playTimer->start();
        if (audioOutput) {
            audioOutput->resume();
        }
        isPlaying = true;
        playButton->setText(tr("Pause"));
    }
}

void MainWindow::stepForward() {
    stepFrame(true);
}

void MainWindow::stepBackward() {
    stepFrame(false);
}

void MainWindow::positionChanged(int position) {
    // show current thumb position as temporary preview
    timeLabel->setText(formatTime(static_cast<qint64>(position) * 1000) + " / " + formatTime(durationMs));
}

void MainWindow::durationChanged(qint64 duration) {
    Q_UNUSED(duration);
}


void MainWindow::setPlaybackRate(int index) {
    static const QVector<double> rates = {0.25, 0.5, 1.0, 1.5, 2.0, 4.0};
    if (index >= 0 && index < rates.size()) {
        double rate = rates[index];
        if (rate > 0) {
            playTimer->setInterval(static_cast<int>(1000.0 / (frameRate * rate)));
            frameRateLabel->setText(tr("FPS: %1").arg(frameRate * rate, 0, 'f', 2));
        }
    }
}

void MainWindow::createTrimStart() {
    trimStartFrame = currentFrameIndex;
    QMessageBox::information(this, tr("Trim Start"), tr("Trim start set to frame %1").arg(trimStartFrame));
}

void MainWindow::createTrimEnd() {
    trimEndFrame = currentFrameIndex;
    if (trimEndFrame <= trimStartFrame) {
        QMessageBox::warning(this, tr("Trim End"), tr("Trim end must be after trim start. Please set again."));
        return;
    }
    QMessageBox::information(this, tr("Trim End"), tr("Trim end set to frame %1").arg(trimEndFrame));
}

void MainWindow::saveTrimmedSegment() {
    if (currentFile.isEmpty()) {
        QMessageBox::warning(this, tr("Error"), tr("No video loaded."));
        return;
    }
    if (trimEndFrame <= trimStartFrame) {
        QMessageBox::warning(this, tr("Error"), tr("Trim range is invalid. set start and end by frame."));
        return;
    }

    QString outFile = QFileDialog::getSaveFileName(this, tr("Save Trimmed Segment"), QString(),
                                                   tr("MP4 Files (*.mp4);;WebM Files (*.webm);;MKV Files (*.mkv);;All Files (*)"));
    if (outFile.isEmpty())
        return;

    QStringList args;
    args << "-y"
         << "-i" << currentFile
         << "-vf" << QString::fromLatin1("select='between(n,%1,%2)'").arg(trimStartFrame).arg(trimEndFrame)
         << "-vsync" << "0"
         << "-c:v" << "libx264"
         << "-preset" << "veryfast"
         << "-crf" << "18"
         << "-c:a" << "copy"
         << outFile;

    QProcess process(this);
    process.start("ffmpeg", args);
    if (!process.waitForStarted(5000)) {
        QMessageBox::critical(this, tr("FFmpeg error"), tr("Failed to start ffmpeg. Ensure ffmpeg is installed."));
        return;
    }
    if (!process.waitForFinished(600000)) {
        process.kill();
        QMessageBox::critical(this, tr("FFmpeg error"), tr("FFmpeg command timed out."));
        return;
    }
    if (process.exitStatus() != QProcess::NormalExit || process.exitCode() != 0) {
        QString err = process.readAllStandardError();
        QMessageBox::critical(this, tr("FFmpeg failed"), tr("ffmpeg failed:\n%1").arg(err));
        return;
    }

    QMessageBox::information(this, tr("Trim saved"), tr("Saved trimmed segment to %1").arg(outFile));
}

void MainWindow::setVolume(int value) {
    if (audioOutput) {
        audioOutput->setVolume(value / 100.0);
    }
}

void MainWindow::jumpToFrame() {
    bool ok;
    qint64 targetFrame = frameInput->text().toLongLong(&ok);
    if (!ok || targetFrame < 0)
        targetFrame = 0;

    if (!formatCtx || videoStreamIndex < 0)
        return;

    gotoFrame(targetFrame);
}

bool MainWindow::gotoFrame(qint64 targetFrame) {
    if (!formatCtx || videoStreamIndex < 0)
        return false;

    if (targetFrame < 0)
        targetFrame = 0;
    if (totalFrameCount > 0 && targetFrame >= totalFrameCount)
        targetFrame = totalFrameCount - 1;

    AVStream *stream = formatCtx->streams[videoStreamIndex];

    AVRational frameTime = {1, 1};
    AVRational inRate = stream->avg_frame_rate;
    if (inRate.den > 0 && inRate.num > 0) {
        frameTime = AVRational{inRate.den, inRate.num};
    } else if (frameRate > 0) {
        int rateNum = static_cast<int>(qRound(frameRate * 1000));
        frameTime = AVRational{1000, rateNum};
    }

    qint64 targetPts = av_rescale_q(targetFrame, frameTime, stream->time_base);
    if (av_seek_frame(formatCtx, videoStreamIndex, targetPts, AVSEEK_FLAG_BACKWARD) < 0)
        return false;

    avcodec_flush_buffers(codecCtx);

    // Reset history buffer; we'll rebuild as we decode
    reverseFrameBuffer.clear();
    reverseBufferStartFrame = targetFrame;

    // Decode until we reach the target frame index
    currentFrameIndex = -1;
    // Seek until the target time is reached (or target frame, whichever comes first)
    while (currentFrameIndex < targetFrame) {
        if (!readNextFrame())
            return false;
    }

    // If requested position is early, ensure we are at least as far as target milliseconds.
    qint64 targetMs = static_cast<qint64>((targetFrame / frameRate) * 1000.0);
    while (currentFramePtsMs < targetMs) {
        if (!readNextFrame())
            break;
    }

    currentFrameIndex = targetFrame;
    currentFramePtsMs = targetMs;
    return true;
}

void MainWindow::stepFrame(bool forward) {
    if (!formatCtx || videoStreamIndex < 0)
        return;

    if (isPlaying) {
        playTimer->stop();
        isPlaying = false;
        playButton->setText(tr("Play"));
    }

    if (forward) {
        readNextFrame();
    } else {
        if (currentFrameIndex <= 0)
            return;

        qint64 targetFrame = currentFrameIndex - 1;
        if (targetFrame >= reverseBufferStartFrame && targetFrame < reverseBufferStartFrame + static_cast<qint64>(reverseFrameBuffer.size())) {
            int idx = static_cast<int>(targetFrame - reverseBufferStartFrame);
            const QImage &cached = reverseFrameBuffer[idx];
            videoLabel->setPixmap(QPixmap::fromImage(cached).scaled(videoLabel->size(), Qt::KeepAspectRatio, Qt::SmoothTransformation));
            currentFrameIndex = targetFrame;
            currentFramePtsMs = static_cast<qint64>((currentFrameIndex / frameRate) * 1000.0);
            int currentSeconds = static_cast<int>(currentFramePtsMs / 1000);
            positionSlider->setValue(qBound(0, currentSeconds, durationSeconds));
            qint64 displayIndex = (currentFrameIndex >= 0) ? (currentFrameIndex + 1) : 0;
            if (totalFrameCount > 0) {
                frameCountLabel->setText(tr("Frame: %1 / %2").arg(displayIndex).arg(totalFrameCount));
            } else {
                frameCountLabel->setText(tr("Frame: %1").arg(displayIndex));
            }

            return;
        }

        gotoFrame(targetFrame);
    }
}



