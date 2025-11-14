# -*- coding: utf-8 -*-
"""
用于本地 ScheduledExecutor 和 PrecisionSleep DLL 的 Python 封装。

该模块提供两个主要类：
1.  ScheduledExecutor: C++ 调度执行器的 Pythonic 封装，
    模仿了 Java 的 ScheduledThreadPoolExecutor 接口。
2.  PrecisionSleep: 高精度睡眠函数的封装。
"""

import ctypes
import os
import sys
import threading
import time
from pathlib import Path
from typing import Callable, Dict, Optional

# 为任务回调定义函数指针类型
# 第一个参数是任务ID (unsigned long long)，第二个参数是用户数据 (py_object)
TaskCallbackFunc = ctypes.CFUNCTYPE(None, ctypes.c_ulonglong, ctypes.py_object)

def _find_dll(dll_name: str = "PrecisionSleep.dll") -> Optional[Path]:
    """
    在通用编译目录或系统路径中查找 DLL。
    在相对于当前脚本的典型 CMake 构建文件夹中搜索。
    """
    # 在脚本目录和父目录中搜索
    search_paths = [Path.cwd()]
    for i in range(3):
        search_paths.append(search_paths[-1].parent)

    # 常见的编译目录名称
    build_dirs = [
        "build",
        "cmake-build-release",
        "cmake-build-debug",
        "cmake-build-release-visual-studio-amd64",
        "out/build/x64-release",
        "out/build/x64-debug",
        # 当前precision_tools.py文件所在目录
        Path(__file__).parent   
    ]

    for base_path in search_paths:
        # 检查基本路径本身
        if (base_path / dll_name).is_file():
            return base_path / dll_name
        
        # 检查通用编译目录
        for build_dir in build_dirs:
            dll_path = base_path / build_dir / dll_name
            if dll_path.is_file():
                return dll_path

    # 回退到系统范围搜索
    if sys.platform == "win32":
        try:
            # 使用系统的 DLL 搜索路径
            loader = ctypes.WinDLL(dll_name)
            return Path(loader._name)
        except (OSError, FileNotFoundError):
            pass

    return None


class ScheduledExecutor:
    """
    一个用于本地 C++ 调度线程池执行器的 Python 封装。

    该类管理本地执行器的生命周期，提供调度任务的方法，
    并确保在 Python 和 C++ 之间安全地处理回调。
    """
    _dll_path = _find_dll()
    if not _dll_path:
        raise FileNotFoundError(
            "找不到 PrecisionSleep.dll。 "
            "请确保它位于系统 PATH 或常见的生成目录中。"
        )
    
    _dll = ctypes.CDLL(str(_dll_path))

    def __init__(self, thread_pool_size: int = 4):
        """
        初始化调度执行器。
        :param thread_pool_size: 线程池中的线程数。
        """
        self._setup_function_signatures()
        
        self._executor = self._dll.ScheduledExecutor_create(thread_pool_size)
        if not self._executor:
            raise RuntimeError("创建本地调度执行器失败。")
        
        if not self._dll.ScheduledExecutor_initialize(self._executor):
            self._dll.ScheduledExecutor_destroy(self._executor)
            raise RuntimeError("初始化本地调度执行器失败。")
            
        self._active = True
        # ctypes 的返回类型不能直接在类型提示中使用，因此我们使用 'object'
        self._tasks: Dict[int, tuple] = {}
        self._task_lock = threading.Lock()

    def _setup_function_signatures(self):
        """为所有 DLL 函数设置 ctypes 的 argtypes 和 restypes。"""
        # ScheduledExecutor 函数
        self._dll.ScheduledExecutor_create.argtypes = [ctypes.c_int]
        self._dll.ScheduledExecutor_create.restype = ctypes.c_void_p
        
        self._dll.ScheduledExecutor_initialize.argtypes = [ctypes.c_void_p]
        self._dll.ScheduledExecutor_initialize.restype = ctypes.c_bool
        
        self._dll.ScheduledExecutor_shutdown.argtypes = [ctypes.c_void_p]
        self._dll.ScheduledExecutor_shutdown.restype = None
        
        self._dll.ScheduledExecutor_destroy.argtypes = [ctypes.c_void_p]
        self._dll.ScheduledExecutor_destroy.restype = None
        
        self._dll.ScheduledExecutor_isShutdown.argtypes = [ctypes.c_void_p]
        self._dll.ScheduledExecutor_isShutdown.restype = ctypes.c_bool
        
        self._dll.ScheduledExecutor_schedule.argtypes = [ctypes.c_void_p, TaskCallbackFunc, ctypes.py_object, ctypes.c_double]
        self._dll.ScheduledExecutor_schedule.restype = ctypes.c_ulonglong
        
        self._dll.ScheduledExecutor_scheduleAtFixedRate.argtypes = [ctypes.c_void_p, TaskCallbackFunc, ctypes.py_object, ctypes.c_double, ctypes.c_double]
        self._dll.ScheduledExecutor_scheduleAtFixedRate.restype = ctypes.c_ulonglong
        
        self._dll.ScheduledExecutor_cancelTask.argtypes = [ctypes.c_void_p, ctypes.c_ulonglong]
        self._dll.ScheduledExecutor_cancelTask.restype = ctypes.c_bool
        
        self._dll.ScheduledExecutor_getThreadPoolSize.argtypes = [ctypes.c_void_p]
        self._dll.ScheduledExecutor_getThreadPoolSize.restype = ctypes.c_int
        
        self._dll.ScheduledExecutor_getPendingTaskCount.argtypes = [ctypes.c_void_p]
        self._dll.ScheduledExecutor_getPendingTaskCount.restype = ctypes.c_ulonglong

    def schedule(self, task: Callable[[int, object], None], delay_ms: float, user_data=None) -> int:
        """
        调度一个一次性任务，在给定延迟后运行。
        :param task: 要执行的可调用对象。应接受两个参数: task_id (int) 和 user_data (任意对象)。
        :param delay_ms: 延迟时间（毫秒）。
        :param user_data: 可选的用户自定义数据，将传递给回调函数。
        :return: 已调度任务的 ID。
        """
        if not self._active:
            raise RuntimeError("执行器已关闭。")

        # 创建包装器，将任务ID与用户数据传递给用户回调
        def wrapper(task_id, _user_data):
            try:
                task(task_id, _user_data)
            except Exception as e:
                print(f"任务 {task_id} 执行出错: {e}")

        c_callback = TaskCallbackFunc(wrapper)
        task_id = self._dll.ScheduledExecutor_schedule(self._executor, c_callback, user_data, delay_ms)

        with self._task_lock:
            self._tasks[task_id] = (c_callback, user_data)

        return task_id

    def schedule_at_fixed_rate(self, task: Callable[[int, object], None], initial_delay_ms: float, period_ms: float, user_data=None) -> int:
        """
        调度一个周期性任务，在初始延迟后以固定周期运行。
        :param task: 要周期性执行的可调用对象。应接受两个参数: task_id (int) 和 user_data (任意对象)。
        :param initial_delay_ms: 初始延迟（毫秒）。
        :param period_ms: 周期（毫秒）。
        :param user_data: 可选的用户自定义数据，将传递给回调函数。
        :return: 已调度任务的 ID。
        """
        if not self._active:
            raise RuntimeError("执行器已关闭。")

        # 创建包装器，将任务ID与用户数据传递给用户回调
        def wrapper(task_id, _user_data):
            try:
                task(task_id, _user_data)
            except Exception as e:
                print(f"任务 {task_id} 执行出错: {e}")

        c_callback = TaskCallbackFunc(wrapper)
        task_id = self._dll.ScheduledExecutor_scheduleAtFixedRate(self._executor, c_callback, user_data, initial_delay_ms, period_ms)

        with self._task_lock:
            self._tasks[task_id] = (c_callback, user_data)

        return task_id

    def cancel_task(self, task_id: int) -> bool:
        """
        取消一个已调度的任务。
        :param task_id: 要取消的任务的 ID。
        :return: 如果任务成功取消，则为 True，否则为 False。
        """
        if not self._active:
            return False
            
        result = self._dll.ScheduledExecutor_cancelTask(self._executor, task_id)
        if result:
            with self._task_lock:
                self._tasks.pop(task_id, None)
        return result

    def get_thread_pool_size(self) -> int:
        """返回配置的线程池大小。"""
        return self._dll.ScheduledExecutor_getThreadPoolSize(self._executor)

    def get_pending_task_count(self) -> int:
        """返回待处理任务的大约数量。"""
        return self._dll.ScheduledExecutor_getPendingTaskCount(self._executor)

    def is_shutdown(self) -> bool:
        """检查执行器是否已关闭。"""
        return self._dll.ScheduledExecutor_isShutdown(self._executor)

    def shutdown(self):
        """
        关闭执行器，允许正在运行的任务完成。
        不会接受新任务。
        """
        if self._active:
            self._dll.ScheduledExecutor_shutdown(self._executor)
            self._active = False

    def __enter__(self):
        return self

    def __exit__(self, exc_type, exc_val, exc_tb):
        self.shutdown()
        # 本地 C++ 析构函数将被调用，它应该等待任务完成。
        # 在这里销毁句柄。
        if self._executor:
            self._dll.ScheduledExecutor_destroy(self._executor)
            self._executor = None
        with self._task_lock:
            self._tasks.clear()

    def __del__(self):
        if self._active:
            self.shutdown()
        if self._executor:
            self._dll.ScheduledExecutor_destroy(self._executor)


class PrecisionSleep:
    """
    本地 PrecisionSleep 函数的 Python 封装。
    """
    _dll_path = _find_dll()
    if not _dll_path:
        raise FileNotFoundError(
            "找不到 PrecisionSleep.dll。 "
            "请确保它位于系统 PATH 或常见的生成目录中。"
        )
    
    _dll = ctypes.CDLL(str(_dll_path))
    _initialized = False

    def __init__(self):
        """初始化 PrecisionSleep 系统。"""
        self._setup_function_signatures()
        if not PrecisionSleep._initialized:
            if not self._dll.PrecisionSleep_initialize():
                raise RuntimeError("初始化 PrecisionSleep 失败。")
            PrecisionSleep._initialized = True

    def _setup_function_signatures(self):
        """为所有 DLL 函数设置 ctypes 的 argtypes 和 restypes。"""
        self._dll.PrecisionSleep_initialize.argtypes = []
        self._dll.PrecisionSleep_initialize.restype = ctypes.c_bool
        
        self._dll.PrecisionSleep_cleanup.argtypes = []
        self._dll.PrecisionSleep_cleanup.restype = None
        
        self._dll.PrecisionSleep_sleep.argtypes = [ctypes.c_double]
        self._dll.PrecisionSleep_sleep.restype = ctypes.c_bool

    @staticmethod
    def sleep(milliseconds: float) -> bool:
        """
        以高精度睡眠指定的持续时间。
        :param milliseconds: 睡眠持续时间（毫秒）。
        :return: 成功时为 True，失败时为 False。
        """
        if not PrecisionSleep._initialized:
            raise RuntimeError("PrecisionSleep 未初始化。")
        return PrecisionSleep._dll.PrecisionSleep_sleep(milliseconds)

    @staticmethod
    def cleanup():
        """清理 PrecisionSleep 系统资源。"""
        if PrecisionSleep._initialized:
            PrecisionSleep._dll.PrecisionSleep_cleanup()
            PrecisionSleep._initialized = False

    def __enter__(self):
        return self

    def __exit__(self, exc_type, exc_val, exc_tb):
        self.cleanup()


# 用法示例
if __name__ == "__main__":
    import pprint
    import statistics
    from contextlib import contextmanager

    def run_accuracy_test(
        test_func: Callable[[float], None],
        delay_ms: float,
        iterations: int,
    ):
        """
        通用测试函数，用于测量和报告定时函数的准确性。

        :param test_func: 要测试的函数，接受一个毫秒为单位的延迟参数。
        :param delay_ms: 目标延迟时间（毫秒）。
        :param iterations: 测试迭代次数。
        """
        errors = []
        total_time_start = time.perf_counter()

        for i in range(iterations):
            start_time = time.perf_counter()
            test_func(delay_ms)
            end_time = time.perf_counter()

            actual_duration = (end_time - start_time) * 1000
            error = actual_duration - delay_ms
            errors.append(error)
            # 动态打印进度
            if (i + 1) % (iterations // 10 or 1) == 0:
                print(f"\r  进度: {i + 1}/{iterations} ({(i + 1) / iterations * 100:.0f}%)", end="")

        total_time_end = time.perf_counter()
        print("\r  测试完成。                                 ")

        # 统计分析
        total_duration_s = total_time_end - total_time_start
        avg_error = statistics.mean(errors)
        min_error = min(errors)
        max_error = max(errors)
        std_dev = statistics.stdev(errors)

        # 创建精细化的误差分桶
        # 1ms以内: 0~0.1, 0.1~0.2, ..., 0.9~1.0
        # 1ms以上: 1~2, 2~3, 3~4, 4~5, >=5
        bins = []
        # 1ms以内，步进0.1ms
        for i in range(10):
            bins.append((i * 0.1, (i + 1) * 0.1))
        # 1ms以上，步进1ms
        for i in range(1, 5):
            bins.append((i, i + 1))
        
        bin_counts = {f"{lower:.1f} ~ {upper:.1f}ms": 0 for lower, upper in bins}
        bin_counts[">= 5.0ms"] = 0
        
        # 统计误差在1ms内的次数
        within_1ms = 0

        for error in errors:
            abs_error = abs(error)
            if abs_error < 1.0:
                within_1ms += 1
            
            placed = False
            for lower, upper in bins:
                if lower <= abs_error < upper:
                    bin_counts[f"{lower:.1f} ~ {upper:.1f}ms"] += 1
                    placed = True
                    break
            if not placed:
                bin_counts[">= 5.0ms"] += 1

        # 打印报告
        print("-" * 60)
        print(f"测试报告: {delay_ms}ms, {iterations} 次迭代")
        print(f"总耗时: {total_duration_s:.2f} 秒")
        print(f"误差统计 (实际 - 目标):")
        print(f"  - 平均值: {avg_error:+.4f} ms")
        print(f"  - 最小值: {min_error:+.4f} ms")
        print(f"  - 最大值: {max_error:+.4f} ms")
        print(f"  - 标准差: {std_dev:.4f} ms")
        print(f"\n误差在 1ms 以内: {within_1ms} 次 ({(within_1ms / iterations) * 100:.2f}%)")
        print("\n误差分布 (绝对值):")
        for bin_label, count in bin_counts.items():
            if count > 0:  # 只显示有数据的分桶
                print(f"  - {bin_label}: {count} 次 ({(count / iterations) * 100:.2f}%)")
        print("-" * 60)


    def test_precision_sleep_accuracy():
        """测试 PrecisionSleep 的准确性。"""
        print("\n" + "="*20 + " 开始测试 PrecisionSleep 准确性 " + "="*20)
        try:
            with PrecisionSleep():
                test_cases = [
                    (1, 10000),
                    (3, 10000),
                    (10, 10000),
                    (20, 3000),
                ]

                for delay, iterations in test_cases:
                    run_accuracy_test(PrecisionSleep.sleep, delay, iterations)

        except (FileNotFoundError, RuntimeError) as e:
            print(f"PrecisionSleep 测试期间出错: {e}")
        print("\n" + "="*20 + " PrecisionSleep 准确性测试结束 " + "="*20)

    def test_scheduled_executor_accuracy():
        """测试 ScheduledExecutor 周期性任务的准确性。"""
        print("\n" + "="*20 + " 开始测试 ScheduledExecutor 准确性 " + "="*20)
        try:
            with ScheduledExecutor(thread_pool_size=4) as executor:
                test_cases = [
                    (1, 10000),
                    (3, 10000),
                    (10, 10000),
                    (20, 3000),
                ]

                for delay, iterations in test_cases:
                    event = threading.Event()
                    
                    def task_wrapper(delay_ms):
                        # 对于 executor，我们需要一个包装器来使用 event
                        def periodic_task(task_id, user_data):
                            event.set()
                        
                        task_id = executor.schedule_at_fixed_rate(periodic_task, delay_ms, delay_ms)
                        event.wait() # 等待第一次触发
                        executor.cancel_task(task_id)
                        event.clear()

                    run_accuracy_test(task_wrapper, delay, iterations)

        except (FileNotFoundError, RuntimeError) as e:
            print(f"ScheduledExecutor 测试期间出错: {e}")
        print("\n" + "="*20 + " ScheduledExecutor 准确性测试结束 " + "="*20)

    def test_scheduled_executor_features():
        """测试 ScheduledExecutor 的核心功能。"""
        print("\n" + "="*20 + " 开始测试 ScheduledExecutor 功能 " + "="*20)
        try:
            with ScheduledExecutor(thread_pool_size=2) as executor:
                print(f"执行器已创建，包含 {executor.get_thread_pool_size()} 个线程。")

                # 1. 测试一次性任务
                print("\n--- 测试: 一次性任务 (schedule) ---")
                one_shot_event = threading.Event()
                user_data_received = {}
                def one_shot_task(task_id, user_data):
                    print(f"  一次性任务 {task_id} 已执行。")
                    user_data_received.update(user_data)
                    one_shot_event.set()

                test_data = {"id": 1, "payload": "test"}
                print("  调度一个 100ms 后执行的一次性任务...")
                executor.schedule(one_shot_task, 100, user_data=test_data)
                one_shot_event.wait(0.2)
                if one_shot_event.is_set() and user_data_received == test_data:
                    print("  [成功] 一次性任务按时执行并传递了正确的数据。")
                else:
                    print("  [失败] 一次性任务未按预期执行。")

                # 2. 测试周期性任务和取消功能
                print("\n--- 测试: 周期性任务和取消 (schedule_at_fixed_rate & cancel_task) ---")
                periodic_counter = 0
                def periodic_task_func(task_id, user_data):
                    nonlocal periodic_counter
                    periodic_counter += 1
                    print(f"\r  周期性任务执行中... 第 {periodic_counter} 次", end="")

                print("  调度一个每 50ms 执行一次的周期性任务...")
                periodic_task_id = executor.schedule_at_fixed_rate(periodic_task_func, 0, 50)
                
                time.sleep(0.28)  # 让它运行大约 5-6 次
                print("\n  正在取消周期性任务...")
                executor.cancel_task(periodic_task_id)
                
                last_count = periodic_counter
                time.sleep(0.2) # 等待以确认任务已停止
                
                if periodic_counter == last_count and last_count > 0:
                    print(f"  [成功] 周期性任务已执行 {last_count} 次并成功停止。")
                else:
                    print(f"  [失败] 周期性任务未按预期停止。 (停止前: {last_count}, 停止后: {periodic_counter})")

                # 3. 测试任务异常处理
                print("\n--- 测试: 任务回调中发生异常 ---")
                error_event = threading.Event()
                def error_task(task_id, user_data):
                    print("  错误任务已执行，即将抛出异常...")
                    error_event.set()
                    raise ValueError("这是一个预期的测试异常")

                # 捕获并检查 stderr 可能很复杂，这里我们只确认任务被执行
                executor.schedule(error_task, 50)
                error_event.wait(0.1)
                if error_event.is_set():
                    print("  [成功] 抛出异常的任务已被执行。请检查控制台是否有错误输出。")
                else:
                    print("  [失败] 抛出异常的任务未执行。")
                
                # 等待一会，确保后台线程处理完异常
                time.sleep(0.2)

                # 4. 测试多线程并发调度
                print("\n--- 测试: 多线程并发调度和取消 ---")
                concurrent_counter = {"value": 0}
                counter_lock = threading.Lock()
                
                def concurrent_task(task_id, user_data):
                    with counter_lock:
                        concurrent_counter["value"] += 1
                
                def concurrent_scheduler():
                    """多个线程同时调度和取消任务"""
                    task_ids = []
                    for _ in range(10):
                        tid = executor.schedule(concurrent_task, 10)
                        task_ids.append(tid)
                    # 取消一半的任务
                    for tid in task_ids[:5]:
                        executor.cancel_task(tid)
                
                threads = []
                for _ in range(5):
                    t = threading.Thread(target=concurrent_scheduler)
                    threads.append(t)
                    t.start()
                
                for t in threads:
                    t.join()
                
                time.sleep(0.1)  # 等待任务执行
                print(f"  [信息] 多线程并发调度完成，共执行了 {concurrent_counter['value']} 个任务")
                print(f"  [成功] 多线程并发操作未导致崩溃")

                # 5. 测试执行器关闭
                print("\n--- 测试: 执行器关闭 ---")
                print(f"  待处理任务数: {executor.get_pending_task_count()}")
                print(f"  执行器是否关闭: {executor.is_shutdown()}")

            print("  执行器上下文已退出。")
            if executor.is_shutdown():
                print("  [成功] 执行器在退出 with 块后已标记为关闭。")
            else:
                print("  [失败] 执行器在退出 with 块后未关闭。")

        except (FileNotFoundError, RuntimeError) as e:
            print(f"ScheduledExecutor 功能测试期间出错: {e}")
        print("\n" + "="*20 + " ScheduledExecutor 功能测试结束 " + "="*20)

    def test_multithreaded_accuracy():
        """测试多线程环境下的定时准确性。"""
        print("\n" + "="*20 + " 开始多线程定时准确性测试 " + "="*20)
        
        try:
            # 测试 PrecisionSleep 在多线程下的准确性
            print("\n--- PrecisionSleep 多线程测试 (5个线程, 每线程1000次, 10ms) ---")
            with PrecisionSleep():
                num_threads = 5
                iterations_per_thread = 1000
                delay_ms = 10.0
                
                all_errors = []
                errors_lock = threading.Lock()
                
                def thread_test():
                    """每个线程独立执行准确性测试"""
                    thread_errors = []
                    for _ in range(iterations_per_thread):
                        start_time = time.perf_counter()
                        PrecisionSleep.sleep(delay_ms)
                        end_time = time.perf_counter()
                        
                        actual_duration = (end_time - start_time) * 1000
                        error = actual_duration - delay_ms
                        thread_errors.append(error)
                    
                    with errors_lock:
                        all_errors.extend(thread_errors)
                
                # 启动多个线程
                threads = []
                start_time = time.perf_counter()
                for i in range(num_threads):
                    t = threading.Thread(target=thread_test, name=f"TestThread-{i}")
                    threads.append(t)
                    t.start()
                
                # 等待所有线程完成
                for t in threads:
                    t.join()
                
                end_time = time.perf_counter()
                
                # 统计分析
                total_iterations = len(all_errors)
                avg_error = statistics.mean(all_errors)
                min_error = min(all_errors)
                max_error = max(all_errors)
                std_dev = statistics.stdev(all_errors)
                
                # 创建精细化的误差分桶
                bins = []
                for i in range(10):
                    bins.append((i * 0.1, (i + 1) * 0.1))
                for i in range(1, 5):
                    bins.append((i, i + 1))
                
                bin_counts = {f"{lower:.1f} ~ {upper:.1f}ms": 0 for lower, upper in bins}
                bin_counts[">= 5.0ms"] = 0
                within_1ms = 0
                
                for error in all_errors:
                    abs_error = abs(error)
                    if abs_error < 1.0:
                        within_1ms += 1
                    
                    placed = False
                    for lower, upper in bins:
                        if lower <= abs_error < upper:
                            bin_counts[f"{lower:.1f} ~ {upper:.1f}ms"] += 1
                            placed = True
                            break
                    if not placed:
                        bin_counts[">= 5.0ms"] += 1
                
                # 打印报告
                print("-" * 60)
                print(f"多线程测试报告: {num_threads} 个线程, 共 {total_iterations} 次迭代")
                print(f"总耗时: {(end_time - start_time):.2f} 秒")
                print(f"误差统计 (实际 - 目标 {delay_ms}ms):")
                print(f"  - 平均值: {avg_error:+.4f} ms")
                print(f"  - 最小值: {min_error:+.4f} ms")
                print(f"  - 最大值: {max_error:+.4f} ms")
                print(f"  - 标准差: {std_dev:.4f} ms")
                print(f"\n误差在 1ms 以内: {within_1ms} 次 ({(within_1ms / total_iterations) * 100:.2f}%)")
                print("\n误差分布 (绝对值):")
                for bin_label, count in bin_counts.items():
                    if count > 0:
                        print(f"  - {bin_label}: {count} 次 ({(count / total_iterations) * 100:.2f}%)")
                print("-" * 60)
            
            # 测试 ScheduledExecutor 在多线程下的准确性
            print("\n--- ScheduledExecutor 多线程测试 (5个线程, 每线程1000次, 10ms) ---")
            with ScheduledExecutor(thread_pool_size=8) as executor:
                num_threads = 5
                iterations_per_thread = 1000
                delay_ms = 10.0
                
                all_errors = []
                errors_lock = threading.Lock()
                
                def thread_test_executor():
                    """每个线程独立执行准确性测试"""
                    thread_errors = []
                    for _ in range(iterations_per_thread):
                        event = threading.Event()
                        
                        def periodic_task(task_id, user_data):
                            event.set()
                        
                        start_time = time.perf_counter()
                        task_id = executor.schedule_at_fixed_rate(periodic_task, delay_ms, delay_ms)
                        event.wait()
                        end_time = time.perf_counter()
                        executor.cancel_task(task_id)
                        
                        actual_duration = (end_time - start_time) * 1000
                        error = actual_duration - delay_ms
                        thread_errors.append(error)
                        event.clear()
                    
                    with errors_lock:
                        all_errors.extend(thread_errors)
                
                # 启动多个线程
                threads = []
                start_time = time.perf_counter()
                for i in range(num_threads):
                    t = threading.Thread(target=thread_test_executor, name=f"ExecutorTestThread-{i}")
                    threads.append(t)
                    t.start()
                
                # 等待所有线程完成
                for t in threads:
                    t.join()
                
                end_time = time.perf_counter()
                
                # 统计分析（与上面相同的代码）
                total_iterations = len(all_errors)
                avg_error = statistics.mean(all_errors)
                min_error = min(all_errors)
                max_error = max(all_errors)
                std_dev = statistics.stdev(all_errors)
                
                bins = []
                for i in range(10):
                    bins.append((i * 0.1, (i + 1) * 0.1))
                for i in range(1, 5):
                    bins.append((i, i + 1))
                
                bin_counts = {f"{lower:.1f} ~ {upper:.1f}ms": 0 for lower, upper in bins}
                bin_counts[">= 5.0ms"] = 0
                within_1ms = 0
                
                for error in all_errors:
                    abs_error = abs(error)
                    if abs_error < 1.0:
                        within_1ms += 1
                    
                    placed = False
                    for lower, upper in bins:
                        if lower <= abs_error < upper:
                            bin_counts[f"{lower:.1f} ~ {upper:.1f}ms"] += 1
                            placed = True
                            break
                    if not placed:
                        bin_counts[">= 5.0ms"] += 1
                
                print("-" * 60)
                print(f"多线程测试报告: {num_threads} 个线程, 共 {total_iterations} 次迭代")
                print(f"总耗时: {(end_time - start_time):.2f} 秒")
                print(f"误差统计 (实际 - 目标 {delay_ms}ms):")
                print(f"  - 平均值: {avg_error:+.4f} ms")
                print(f"  - 最小值: {min_error:+.4f} ms")
                print(f"  - 最大值: {max_error:+.4f} ms")
                print(f"  - 标准差: {std_dev:.4f} ms")
                print(f"\n误差在 1ms 以内: {within_1ms} 次 ({(within_1ms / total_iterations) * 100:.2f}%)")
                print("\n误差分布 (绝对值):")
                for bin_label, count in bin_counts.items():
                    if count > 0:
                        print(f"  - {bin_label}: {count} 次 ({(count / total_iterations) * 100:.2f}%)")
                print("-" * 60)
        
        except (FileNotFoundError, RuntimeError) as e:
            print(f"多线程测试期间出错: {e}")
        print("\n" + "="*20 + " 多线程定时准确性测试结束 " + "="*20)

    def test_multi_task_accuracy():
        """测试多任务场景下的定时准确性（100个并发任务）。"""
        print("\n" + "="*20 + " 开始多任务定时准确性测试 " + "="*20)
        
        try:
            print("\n--- ScheduledExecutor 多任务测试 (100个并发周期性任务, 10ms周期, 运行5秒) ---")
            with ScheduledExecutor(thread_pool_size=8) as executor:
                num_tasks = 100
                period_ms = 10.0
                test_duration_s = 5.0
                
                # 用于记录每个任务的执行时间
                task_data = {}
                data_lock = threading.Lock()
                
                def create_periodic_task(task_index):
                    """为每个任务创建一个独立的回调函数"""
                    def task_callback(task_id, user_data):
                        current_time = time.perf_counter()
                        with data_lock:
                            if task_index not in task_data:
                                task_data[task_index] = {
                                    'timestamps': [],
                                    'start_time': current_time
                                }
                            task_data[task_index]['timestamps'].append(current_time)
                    return task_callback
                
                # 启动100个周期性任务
                print(f"  正在启动 {num_tasks} 个周期性任务...")
                task_ids = []
                start_time = time.perf_counter()
                
                for i in range(num_tasks):
                    task_callback = create_periodic_task(i)
                    tid = executor.schedule_at_fixed_rate(task_callback, 0, period_ms)
                    task_ids.append(tid)
                
                print(f"  所有任务已启动，运行 {test_duration_s} 秒...")
                time.sleep(test_duration_s)
                
                # 停止所有任务
                print("  正在停止所有任务...")
                for tid in task_ids:
                    executor.cancel_task(tid)
                
                end_time = time.perf_counter()
                time.sleep(0.1)  # 等待最后的回调完成
                
                # 分析结果
                print("\n  分析任务执行数据...")
                all_errors = []
                total_executions = 0
                
                for task_index, data in task_data.items():
                    timestamps = data['timestamps']
                    if len(timestamps) < 2:
                        continue
                    
                    # 计算每次执行之间的时间间隔
                    for i in range(1, len(timestamps)):
                        interval = (timestamps[i] - timestamps[i-1]) * 1000  # 转换为毫秒
                        error = interval - period_ms
                        all_errors.append(error)
                    
                    total_executions += len(timestamps)
                
                if not all_errors:
                    print("  [警告] 没有收集到足够的数据")
                    return
                
                # 统计分析
                avg_error = statistics.mean(all_errors)
                min_error = min(all_errors)
                max_error = max(all_errors)
                std_dev = statistics.stdev(all_errors)
                
                # 创建精细化的误差分桶
                bins = []
                for i in range(10):
                    bins.append((i * 0.1, (i + 1) * 0.1))
                for i in range(1, 5):
                    bins.append((i, i + 1))
                
                bin_counts = {f"{lower:.1f} ~ {upper:.1f}ms": 0 for lower, upper in bins}
                bin_counts[">= 5.0ms"] = 0
                within_1ms = 0
                
                for error in all_errors:
                    abs_error = abs(error)
                    if abs_error < 1.0:
                        within_1ms += 1
                    
                    placed = False
                    for lower, upper in bins:
                        if lower <= abs_error < upper:
                            bin_counts[f"{lower:.1f} ~ {upper:.1f}ms"] += 1
                            placed = True
                            break
                    if not placed:
                        bin_counts[">= 5.0ms"] += 1
                
                # 打印报告
                print("-" * 60)
                print(f"多任务测试报告: {num_tasks} 个并发任务")
                print(f"测试时长: {test_duration_s} 秒")
                print(f"总执行次数: {total_executions}")
                print(f"分析的时间间隔: {len(all_errors)} 个")
                print(f"平均每个任务执行: {total_executions / num_tasks:.1f} 次")
                print(f"\n误差统计 (实际间隔 - 目标 {period_ms}ms):")
                print(f"  - 平均值: {avg_error:+.4f} ms")
                print(f"  - 最小值: {min_error:+.4f} ms")
                print(f"  - 最大值: {max_error:+.4f} ms")
                print(f"  - 标准差: {std_dev:.4f} ms")
                print(f"\n误差在 1ms 以内: {within_1ms} 次 ({(within_1ms / len(all_errors)) * 100:.2f}%)")
                print("\n误差分布 (绝对值):")
                for bin_label, count in bin_counts.items():
                    if count > 0:
                        print(f"  - {bin_label}: {count} 次 ({(count / len(all_errors)) * 100:.2f}%)")
                print("-" * 60)
        
        except (FileNotFoundError, RuntimeError) as e:
            print(f"多任务测试期间出错: {e}")
        print("\n" + "="*20 + " 多任务定时准确性测试结束 " + "="*20)


    # 运行所有测试
    print("\n" + "="*50)
    print("  precision_tools 综合测试套件")
    print("="*50)
    
    test_precision_sleep_accuracy()
    test_scheduled_executor_accuracy()
    test_multithreaded_accuracy()
    test_multi_task_accuracy()
    test_scheduled_executor_features()
    
    print("\n" + "="*50)
    print("  所有测试已完成")
    print("="*50)
