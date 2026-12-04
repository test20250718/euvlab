//! PR3-03: 后台任务队列。
//!
//! 计算在独立 worker 线程上串行执行，UI 线程只做提交、轮询和取消。
//! 所有跨线程数据都通过 mpsc / Arc / Mutex / AtomicBool 传递，不共享 C 指针。

#![allow(dead_code)]

use crate::ffi::EuvKernel;
use std::fmt;
use std::sync::atomic::{AtomicBool, Ordering};
use std::sync::{mpsc, Arc, Mutex, MutexGuard};
use std::thread::{self, JoinHandle};

/// 作业类型。当前 PR 只按 json 透传命令，类型用于后续面板分派。
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum JobKind {
    Simulate,
    Sweep,
    ProcessWindow,
}

/// 一次作业请求：调用方给出 id，结果事件按 id 回传。
#[derive(Debug, Clone, PartialEq, Eq)]
pub struct JobRequest {
    pub id: u64,
    pub kind: JobKind,
    pub json: String,
}

/// UI 侧可见的作业状态。
#[derive(Debug, Clone, PartialEq, Eq)]
pub enum JobStatus {
    Idle,
    Queued,
    Running { phase: String },
    Done,
    Failed(String),
    Cancelled,
}

impl fmt::Display for JobStatus {
    fn fmt(&self, f: &mut fmt::Formatter<'_>) -> fmt::Result {
        match self {
            Self::Idle => write!(f, "空闲"),
            Self::Queued => write!(f, "已排队"),
            Self::Running { phase } => write!(f, "执行中（{}）", phase),
            Self::Done => write!(f, "完成"),
            Self::Failed(e) => write!(f, "失败：{}", e),
            Self::Cancelled => write!(f, "已取消"),
        }
    }
}

/// worker 回传给 UI 的事件。
#[derive(Debug, Clone, PartialEq, Eq)]
pub enum WorkerEvent {
    Started(u64),
    Progress { id: u64, phase: String },
    Completed { id: u64, json: String },
    Failed { id: u64, error: String },
    Cancelled(u64),
}

/// 仅内部使用的控制消息：作业或关闭。
enum WorkerCommand {
    Job(JobRequest),
    Shutdown,
}

/// 纯状态机更新：不接触 DLL，便于无 DLL 单测。
/// Failed / Cancelled 属于回滚：不保留上一次成功结果。
pub fn apply_event(
    status: &mut JobStatus,
    last_result: &mut Option<String>,
    event: WorkerEvent,
) {
    match event {
        WorkerEvent::Started(_) => {
            *status = JobStatus::Running {
                phase: "已启动".to_string(),
            };
        }
        WorkerEvent::Progress { phase, .. } => {
            *status = JobStatus::Running { phase };
        }
        WorkerEvent::Completed { json, .. } => {
            *status = JobStatus::Done;
            *last_result = Some(json);
        }
        WorkerEvent::Failed { error, .. } => {
            *status = JobStatus::Failed(error);
            *last_result = None;
        }
        WorkerEvent::Cancelled(_) => {
            *status = JobStatus::Cancelled;
            *last_result = None;
        }
    }
}

/// 单 worker 的任务队列。`Drop` 会发 Shutdown 并 join，避免线程泄漏。
pub struct TaskQueue {
    // 保留 kernel 供 cancel() 调用；Arc 与 worker 共享同一实例。
    kernel: Arc<EuvKernel>,
    tx: mpsc::Sender<WorkerCommand>,
    rx: mpsc::Receiver<WorkerEvent>,
    worker: Option<JoinHandle<()>>,
    cancel_flag: Arc<AtomicBool>,
    // 当前会话的 C handle；只在 worker 写、在 cancel() 只读一份快照。
    live_handle: Arc<Mutex<Option<i32>>>,
    status: JobStatus,
    last_result: Option<String>,
}

impl TaskQueue {
    /// 启动一个 worker 线程。多个作业在 worker 上串行处理，不并发使用同一会话。
    pub fn new(kernel: Arc<EuvKernel>) -> Self {
        let (tx, job_rx) = mpsc::channel::<WorkerCommand>();
        let (event_tx, rx) = mpsc::channel::<WorkerEvent>();
        let cancel_flag = Arc::new(AtomicBool::new(false));
        let live_handle = Arc::new(Mutex::new(None::<i32>));

        let worker_kernel = Arc::clone(&kernel);
        let worker_cancel = Arc::clone(&cancel_flag);
        let worker_handle = Arc::clone(&live_handle);
        let worker = thread::spawn(move || {
            run_worker(
                worker_kernel,
                job_rx,
                event_tx,
                worker_cancel,
                worker_handle,
            );
        });

        Self {
            kernel,
            tx,
            rx,
            worker: Some(worker),
            cancel_flag,
            live_handle,
            status: JobStatus::Idle,
            last_result: None,
        }
    }

    /// 提交作业。成功时状态切到 Queued；新作业会清除上一次的取消请求。
    pub fn submit(&mut self, job: JobRequest) -> Result<(), String> {
        self.cancel_flag.store(false, Ordering::SeqCst);
        self.tx
            .send(WorkerCommand::Job(job))
            .map_err(|e| format!("任务队列已关闭，无法提交作业：{}", e))?;
        self.status = JobStatus::Queued;
        Ok(())
    }

    /// 队列级取消：设置协作标志，并给当前会话句柄置内核取消标志。
    ///
    /// 事实澄清：`core/src/api/Session.h` 的 `cancel()` 只是设置一个协作标志，
    /// 当前 C++ 命令实现并不检查该标志。因此这里的取消语义是
    /// “队列级/作业间取消 + 给内核置标志”，不能承诺强制中断正在执行的 C 调用：
    /// 已开始的 `exec` 仍会跑完，worker 在其返回后不再上报成功结果。
    pub fn cancel(&self) {
        self.cancel_flag.store(true, Ordering::SeqCst);

        // 先取出句柄快照并释放锁，避免持锁调用 FFI 阻塞 worker 清理句柄。
        let handle = match self.live_handle.lock() {
            Ok(guard) => *guard,
            Err(poisoned) => *poisoned.into_inner(),
        };
        if let Some(handle) = handle {
            // 不解包 FFI 调用；失败只忽略，错误文本仍可由内核 last_error 查询。
            let _ = self.kernel.cancel(handle);
        }
    }

    /// 排空事件并更新状态；返回本次排空到的事件，便于测试与调试。
    pub fn poll(&mut self) -> Vec<WorkerEvent> {
        let mut drained = Vec::new();
        loop {
            match self.rx.try_recv() {
                Ok(event) => {
                    apply_event(&mut self.status, &mut self.last_result, event.clone());
                    drained.push(event);
                }
                Err(mpsc::TryRecvError::Empty) | Err(mpsc::TryRecvError::Disconnected) => break,
            }
        }
        drained
    }

    pub fn status(&self) -> &JobStatus {
        &self.status
    }

    pub fn last_result(&self) -> Option<&str> {
        self.last_result.as_deref()
    }

    pub fn take_last_result(&mut self) -> Option<String> {
        self.last_result.take()
    }
}

impl Drop for TaskQueue {
    fn drop(&mut self) {
        let _ = self.tx.send(WorkerCommand::Shutdown);
        // 如果 worker 正在 exec，join 会等待本次 C 调用返回；C++ 侧没有强制中断点。
        if let Some(worker) = self.worker.take() {
            let _ = worker.join();
        }
    }
}

/// 取句柄锁；即使锁被污染也继续读取快照，不让 UI 线程 panic。
fn lock_handle(live_handle: &Mutex<Option<i32>>) -> MutexGuard<'_, Option<i32>> {
    live_handle
        .lock()
        .unwrap_or_else(|poisoned| poisoned.into_inner())
}

/// worker 主循环：唯一使用 `kernel.session()` 的地方。
fn run_worker(
    kernel: Arc<EuvKernel>,
    jobs: mpsc::Receiver<WorkerCommand>,
    events: mpsc::Sender<WorkerEvent>,
    cancel_flag: Arc<AtomicBool>,
    live_handle: Arc<Mutex<Option<i32>>>,
) {
    while let Ok(command) = jobs.recv() {
        let job = match command {
            WorkerCommand::Shutdown => break,
            WorkerCommand::Job(job) => job,
        };

        // 作业开始前检查取消：已取消则不上报 Started，也不调用 exec。
        // 注意这里用 load 而非 swap：一次取消应覆盖当时已排队的所有作业，
        // 标志只在下一次 submit() 时复位，避免只取消队首一个作业。
        if cancel_flag.load(Ordering::SeqCst) {
            let _ = events.send(WorkerEvent::Cancelled(job.id));
            continue;
        }

        // 每个作业独立 RAII 会话；多个作业串行，不并发使用同一会话。
        let session = match kernel.session() {
            Ok(session) => session,
            Err(e) => {
                let _ = events.send(WorkerEvent::Failed {
                    id: job.id,
                    error: e.to_string(),
                });
                continue;
            }
        };

        {
            let mut guard = lock_handle(&live_handle);
            *guard = Some(session.handle());
        }
        let _ = events.send(WorkerEvent::Started(job.id));
        let _ = events.send(WorkerEvent::Progress {
            id: job.id,
            phase: "执行中".to_string(),
        });

        // ffi::Session::exec 内部已把 C 字符串立即拷贝为拥有值的 String。
        let outcome = session.exec(&job.json);

        // 作业完成后再次检查取消：协作标志置位时回滚为 Cancelled。
        // 与作业前检查一致使用 load，保持一次取消覆盖整个待处理队列。
        if cancel_flag.load(Ordering::SeqCst) {
            let _ = events.send(WorkerEvent::Cancelled(job.id));
        } else {
            let event = match outcome {
                Ok(json) => WorkerEvent::Completed {
                    id: job.id,
                    json,
                },
                Err(e) => WorkerEvent::Failed {
                    id: job.id,
                    error: e.to_string(),
                },
            };
            let _ = events.send(event);
        }

        {
            let mut guard = lock_handle(&live_handle);
            *guard = None;
        }
        // session 在此离开作用域，自动 destroy；C 指针不跨线程留存。
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use std::path::PathBuf;
    use std::time::{Duration, Instant};

    fn version_job(id: u64) -> JobRequest {
        JobRequest {
            id,
            kind: JobKind::Simulate,
            json: "{\"cmd\":\"version\"}".to_string(),
        }
    }

    #[test]
    fn apply_event_queued_running_completed_done() {
        let mut status = JobStatus::Queued;
        let mut last_result: Option<String> = None;

        apply_event(&mut status, &mut last_result, WorkerEvent::Started(1));
        assert_eq!(
            status,
            JobStatus::Running {
                phase: "已启动".to_string()
            }
        );
        apply_event(
            &mut status,
            &mut last_result,
            WorkerEvent::Progress {
                id: 1,
                phase: "执行中".to_string(),
            },
        );
        assert_eq!(
            status,
            JobStatus::Running {
                phase: "执行中".to_string()
            }
        );
        apply_event(
            &mut status,
            &mut last_result,
            WorkerEvent::Completed {
                id: 1,
                json: "{\"version\":\"0.3\"}".to_string(),
            },
        );
        assert_eq!(status, JobStatus::Done);
        assert_eq!(last_result.as_deref(), Some("{\"version\":\"0.3\"}"));
    }

    #[test]
    fn apply_event_failed_rolls_back_and_clears_last_result() {
        let mut status = JobStatus::Running {
            phase: "执行中".to_string(),
        };
        let mut last_result = Some("上次的成功结果".to_string());

        apply_event(
            &mut status,
            &mut last_result,
            WorkerEvent::Failed {
                id: 2,
                error: "执行出错".to_string(),
            },
        );
        assert_eq!(status, JobStatus::Failed("执行出错".to_string()));
        assert_eq!(last_result, None);
    }

    #[test]
    fn apply_event_cancelled_rolls_back_and_clears_last_result() {
        let mut status = JobStatus::Running {
            phase: "执行中".to_string(),
        };
        let mut last_result = Some("上次的成功结果".to_string());

        apply_event(&mut status, &mut last_result, WorkerEvent::Cancelled(3));
        assert_eq!(status, JobStatus::Cancelled);
        assert_eq!(last_result, None);
    }

    fn load_kernel_or_skip() -> Option<Arc<EuvKernel>> {
        let raw = match std::env::var_os("EUV_DLL_PATH") {
            Some(value) if !value.is_empty() => value,
            _ => {
                eprintln!("EUV_DLL_PATH 未设置，跳过 PR3-03 真实 DLL 集成测试");
                return None;
            }
        };
        let path = PathBuf::from(raw);
        match EuvKernel::load(&path) {
            Ok(kernel) => Some(Arc::new(kernel)),
            Err(e) => panic!("加载内核 DLL 失败：{}", e),
        }
    }

    fn is_terminal(event: &WorkerEvent) -> bool {
        matches!(
            event,
            WorkerEvent::Completed { .. } | WorkerEvent::Failed { .. } | WorkerEvent::Cancelled(_)
        )
    }

    /// 短轮询等待 n 个终态事件；不依赖长 sleep。
    fn wait_for_terminal_events(
        queue: &mut TaskQueue,
        wanted: usize,
        timeout: Duration,
    ) -> Vec<WorkerEvent> {
        let deadline = Instant::now() + timeout;
        let mut collected = Vec::new();
        while Instant::now() < deadline {
            collected.extend(queue.poll());
            if collected.iter().filter(|e| is_terminal(e)).count() >= wanted {
                return collected;
            }
            thread::sleep(Duration::from_millis(5));
        }
        collected
    }

    #[test]
    fn real_dll_three_jobs_and_cancel_and_stress() {
        let kernel = match load_kernel_or_skip() {
            Some(kernel) => kernel,
            None => return,
        };

        // 1) 三个 version 作业串行完成，最终状态 Done 且结果含 version。
        {
            let mut queue = TaskQueue::new(Arc::clone(&kernel));
            for id in 1..=3 {
                match queue.submit(version_job(id)) {
                    Ok(()) => {}
                    Err(e) => panic!("提交作业 {} 失败：{}", id, e),
                }
            }
            let events = wait_for_terminal_events(&mut queue, 3, Duration::from_secs(3));
            let completed = events
                .iter()
                .filter(|e| matches!(e, WorkerEvent::Completed { .. }))
                .count();
            assert_eq!(completed, 3, "三个 version 作业都应成功完成");
            assert_eq!(queue.status(), &JobStatus::Done);
            match queue.last_result() {
                Some(json) => assert!(json.contains("version"), "结果应含 version：{}", json),
                None => panic!("完成作业后 last_result 不应为空"),
            }
        }

        // 2) 先做一次成功作业，再提交后立即取消：结果回滚，不保留旧结果。
        {
            let mut queue = TaskQueue::new(Arc::clone(&kernel));
            match queue.submit(version_job(10)) {
                Ok(()) => {}
                Err(e) => panic!("提交预热作业失败：{}", e),
            }
            let _ = wait_for_terminal_events(&mut queue, 1, Duration::from_secs(3));
            match queue.last_result() {
                Some(json) => assert!(json.contains("version")),
                None => panic!("预热作业应产生结果"),
            }

            match queue.submit(version_job(11)) {
                Ok(()) => {}
                Err(e) => panic!("提交取消测试作业失败：{}", e),
            }
            queue.cancel();
            let events = wait_for_terminal_events(&mut queue, 1, Duration::from_secs(3));
            assert!(
                events
                    .iter()
                    .any(|e| matches!(e, WorkerEvent::Cancelled(11))),
                "取消后应收到 Cancelled(11)，实际事件：{:?}",
                events
            );
            assert_eq!(queue.status(), &JobStatus::Cancelled);
            assert_eq!(queue.last_result(), None, "取消后不应保留上一次成功结果");
        }

        // 3) 多作业取消：一次取消应覆盖当时已排队的全部作业。
        {
            let mut queue = TaskQueue::new(Arc::clone(&kernel));
            for id in 20..=22 {
                match queue.submit(version_job(id)) {
                    Ok(()) => {}
                    Err(e) => panic!("提交作业 {} 失败：{}", id, e),
                }
            }
            queue.cancel();
            let events = wait_for_terminal_events(&mut queue, 3, Duration::from_secs(3));
            let cancelled = events
                .iter()
                .filter(|e| matches!(e, WorkerEvent::Cancelled(_)))
                .count();
            assert_eq!(
                cancelled, 3,
                "一次取消应覆盖全部 3 个排队作业，实际事件：{:?}",
                events
            );
            assert_eq!(queue.status(), &JobStatus::Cancelled);
            assert_eq!(queue.last_result(), None);
        }

        // 4) 压力：20 次 submit + poll。离开作用域时 Drop 发 Shutdown 并 join，
        //    能正常走到这里即没有卡死、panic 或残留线程。
        {
            let mut queue = TaskQueue::new(kernel);
            for id in 100..120 {
                match queue.submit(version_job(id)) {
                    Ok(()) => {}
                    Err(e) => panic!("压力测试提交作业 {} 失败：{}", id, e),
                }
                let _ = wait_for_terminal_events(&mut queue, 1, Duration::from_secs(3));
            }
        }
    }
}
