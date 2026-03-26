package com.e4a.runtime.components.impl.android.串口通讯类库;

import android.os.Bundle;
import android.os.Handler;
import android.os.Message;
import android_serialport_api.SerialPort;
import android_serialport_api.SerialPortFinder;
import com.e4a.runtime.components.ComponentContainer;
import com.e4a.runtime.components.impl.ComponentImpl;
import com.e4a.runtime.events.EventDispatcher;
import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.IOException;

public class 串口通讯Impl extends ComponentImpl implements 串口通讯 {
  public FileOutputStream mOutputStream;
  public FileInputStream mInputStream;
  public SerialPort sp;
  public ReadThread mReadThread;
  private final Handler mHandler =
      new Handler() {
        @Override
        public void handleMessage(Message msg) {
          if (msg.what == 1) {
            byte[] data = msg.getData().getByteArray("byte");
            if (data != null) {
              收到数据(data);
            }
          }
        }
      };

  public 串口通讯Impl(ComponentContainer componentContainer) {
    super(componentContainer);
    this.sp = null;
  }

  @Override
  public String[] 取设备路径列表() {
    SerialPortFinder finder = new SerialPortFinder();
    return finder.getAllDevicesPath();
  }

  @Override
  public synchronized boolean 打开串口(String 设备路径, int 波特率) {
    关闭串口();
    try {
      SerialPort port = new SerialPort(new File(设备路径), 波特率, 0);
      FileInputStream inputStream = (FileInputStream) port.getInputStream();
      FileOutputStream outputStream = (FileOutputStream) port.getOutputStream();

      this.sp = port;
      this.mInputStream = inputStream;
      this.mOutputStream = outputStream;

      ReadThread readThread = new ReadThread(inputStream);
      this.mReadThread = readThread;
      readThread.start();
      return true;
    } catch (SecurityException e) {
      e.printStackTrace();
      清理状态();
      return false;
    } catch (IOException e) {
      e.printStackTrace();
      清理状态();
      return false;
    }
  }

  @Override
  public synchronized void 发送数据(byte[] 数据) {
    if (this.mOutputStream == null || 数据 == null) {
      return;
    }
    try {
      this.mOutputStream.write(数据);
      this.mOutputStream.flush();
    } catch (IOException e) {
      e.printStackTrace();
    }
  }

  @Override
  public synchronized void 关闭串口() {
    ReadThread readThread = this.mReadThread;
    this.mReadThread = null;
    if (readThread != null) {
      readThread.interrupt();
    }

    安静关闭(this.mInputStream);
    this.mInputStream = null;

    安静关闭(this.mOutputStream);
    this.mOutputStream = null;

    if (this.sp != null) {
      this.sp.close();
      this.sp = null;
    }
  }

  @Override
  public void 收到数据(byte[] 数据) {
    EventDispatcher.dispatchEvent(this, "收到数据", new Object[] {数据});
  }

  private void 清理状态() {
    安静关闭(this.mInputStream);
    安静关闭(this.mOutputStream);
    this.mInputStream = null;
    this.mOutputStream = null;
    if (this.sp != null) {
      this.sp.close();
      this.sp = null;
    }
    this.mReadThread = null;
  }

  private void 安静关闭(FileInputStream inputStream) {
    if (inputStream == null) {
      return;
    }
    try {
      inputStream.close();
    } catch (IOException ignored) {
    }
  }

  private void 安静关闭(FileOutputStream outputStream) {
    if (outputStream == null) {
      return;
    }
    try {
      outputStream.close();
    } catch (IOException ignored) {
    }
  }

  class ReadThread extends Thread {
    private final FileInputStream inputStream;

    private ReadThread(FileInputStream inputStream) {
      this.inputStream = inputStream;
    }

    @Override
    public void run() {
      super.run();
      byte[] buffer = new byte[1024];
      while (!isInterrupted()) {
        int size;
        try {
          size = this.inputStream.read(buffer);
        } catch (IOException e) {
          if (!isInterrupted()) {
            e.printStackTrace();
          }
          return;
        }

        if (size < 0) {
          return;
        }
        if (size == 0) {
          continue;
        }

        byte[] data = new byte[size];
        System.arraycopy(buffer, 0, data, 0, size);
        Bundle bundle = new Bundle();
        bundle.putByteArray("byte", data);
        Message message = new Message();
        message.setData(bundle);
        message.what = 1;
        mHandler.sendMessage(message);
      }
    }
  }
}
