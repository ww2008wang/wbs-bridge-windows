package com.wbsbd.probe;

/** 探针日志回调（实现方负责切回主线程）。 */
public interface ProbeLog {
    void log(String s);
}
