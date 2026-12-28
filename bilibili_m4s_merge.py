import os
import subprocess
import tempfile
import tkinter as tk
from tkinter import ttk, filedialog, messagebox
import json
import threading

class M4SMergeGUI:
    def __init__(self, root):
        self.root = root
        self.root.title("Bilibili M4S批量合并工具")
        self.root.geometry("820x640")
        self.temp_files = []
        self._stop_flag = False  # 停止任务标记
        self._working = False

        self.var_input = tk.StringVar()
        self.var_output = tk.StringVar()
        self.var_ffmpeg = tk.StringVar(value="ffmpeg.exe")
        self.var_resolution = tk.StringVar()
        self.var_fix_pc_header = tk.BooleanVar(value=True)
        self.var_skip_exists = tk.BooleanVar(value=True)
        self.var_filename_template = tk.StringVar(value="{index}.mp4")

        row_idx = 0
        # 输入目录
        ttk.Label(root, text="输入根目录:").grid(row=row_idx, column=0, sticky="w", padx=8, pady=6)
        ttk.Entry(root, textvariable=self.var_input, width=70).grid(row=row_idx, column=1, padx=8, pady=6)
        ttk.Button(root, text="浏览", command=self.browse_input).grid(row=row_idx, column=2, padx=4, pady=6)
        row_idx += 1

        # 输出目录
        ttk.Label(root, text="输出目录:").grid(row=row_idx, column=0, sticky="w", padx=8, pady=6)
        ttk.Entry(root, textvariable=self.var_output, width=70).grid(row=row_idx, column=1, padx=8, pady=6)
        ttk.Button(root, text="浏览", command=self.browse_output).grid(row=row_idx, column=2, padx=4, pady=6)
        row_idx += 1

        # ffmpeg路径
        ttk.Label(root, text="ffmpeg.exe路径:").grid(row=row_idx, column=0, sticky="w", padx=8, pady=6)
        ttk.Entry(root, textvariable=self.var_ffmpeg, width=70).grid(row=row_idx, column=1, padx=8, pady=6)
        ttk.Button(root, text="选择ffmpeg", command=self.browse_ffmpeg).grid(row=row_idx, column=2, padx=4, pady=6)
        row_idx += 1

        # 分辨率
        ttk.Label(root, text="输出分辨率(空=流复制):").grid(row=row_idx, column=0, sticky="w", padx=8, pady=6)
        ttk.Entry(root, textvariable=self.var_resolution, width=70).grid(row=row_idx, column=1, padx=8, pady=6)
        ttk.Label(root, text="例:1920x1080", foreground="gray").grid(row=row_idx, column=2, padx=4, pady=6)
        row_idx +=1

        # 文件名模板
        ttk.Label(root, text="文件名模板:").grid(row=row_idx, column=0, sticky="w", padx=8, pady=6)
        ttk.Entry(root, textvariable=self.var_filename_template, width=70).grid(row=row_idx, column=1, padx=8, pady=6)
        ttk.Label(root, text="{index}=序号", foreground="gray").grid(row=row_idx, column=2, padx=4, pady=6)
        row_idx +=1

        # 复选框选项
        frame_check = ttk.Frame(root)
        frame_check.grid(row=row_idx, column=0, columnspan=3, padx=8, pady=4, sticky="w")
        ttk.Checkbutton(frame_check, text="自动修复PC客户端m4s头部(剔除前9字节)", variable=self.var_fix_pc_header).pack(side="left", padx=(0,18))
        ttk.Checkbutton(frame_check, text="跳过已经存在的输出mp4", variable=self.var_skip_exists).pack(side="left")
        row_idx +=1

        # 功能按钮行1：开始、停止
        frame_btn1 = ttk.Frame(root)
        frame_btn1.grid(row=row_idx, column=0, columnspan=3, pady=8)
        self.btn_start = ttk.Button(frame_btn1, text="开始批量合并", command=self.start_work_thread)
        self.btn_start.pack(side="left", padx=6)
        self.btn_stop = ttk.Button(frame_btn1, text="停止任务", command=self.request_stop, state="disabled")
        self.btn_stop.pack(side="left", padx=6)

        ttk.Separator(frame_btn1, orient="vertical").pack(side="left", padx=12, fill="y")

        ttk.Button(frame_btn1, text="保存配置", command=self.save_config).pack(side="left", padx=6)
        ttk.Button(frame_btn1, text="加载配置", command=self.load_config).pack(side="left", padx=6)
        ttk.Button(frame_btn1, text="导出日志", command=self.export_log).pack(side="left", padx=6)
        row_idx +=1

        ttk.Label(root, text="运行日志:").grid(row=row_idx, column=0, sticky="nw", padx=8, pady=4)
        row_idx +=1
        self.log_text = tk.Text(root, height=20, wrap="word")
        self.log_text.grid(row=row_idx, column=0, columnspan=3, padx=8, pady=4, sticky="nsew")
        scroll = ttk.Scrollbar(root, command=self.log_text.yview)
        scroll.grid(row=row_idx, column=3, sticky="ns")
        self.log_text.configure(yscrollcommand=scroll.set)

        root.grid_rowconfigure(row_idx, weight=1)
        root.grid_columnconfigure(1, weight=1)

        self.root.protocol("WM_DELETE_WINDOW", self.on_close)

    def log(self, msg):
        """线程安全写日志"""
        def _append():
            self.log_text.insert(tk.END, msg + "\n")
            self.log_text.see(tk.END)
        self.root.after(0, _append)

    def browse_input(self):
        p = filedialog.askdirectory(title="选择输入根目录")
        if p:
            self.var_input.set(p)

    def browse_output(self):
        p = filedialog.askdirectory(title="选择输出保存目录")
        if p:
            self.var_output.set(p)

    def browse_ffmpeg(self):
        fp = filedialog.askopenfilename(title="选择ffmpeg.exe", filetypes=[("ffmpeg","ffmpeg.exe"),("全部文件","*.*")])
        if fp:
            self.var_ffmpeg.set(fp)

    def scan_all_m4s_pairs(self, root_dir):
        pairs = []
        target_subdir_names = {"16", "32", "64"}
        for dirpath, dirnames, filenames in os.walk(root_dir):
            for subname in target_subdir_names:
                check_dir = os.path.join(dirpath, subname)
                v = os.path.join(check_dir, "video.m4s")
                a = os.path.join(check_dir, "audio.m4s")
                if os.path.isfile(v) and os.path.isfile(a):
                    pairs.append((v,a))
        return pairs

    def fix_m4s_9byte_header(self, filepath):
        if not self.var_fix_pc_header.get():
            return filepath

        with open(filepath, "rb") as f:
            head_9 = f.read(9)
            if head_9[4:8] == b"ftyp":
                return filepath
            f.seek(9)
            real_data = f.read()

        tmp_fd, tmp_path = tempfile.mkstemp(suffix=".m4s")
        os.close(tmp_fd)
        with open(tmp_path, "wb") as fw:
            fw.write(real_data)
        self.temp_files.append(tmp_path)
        self.log(f"⚠ 检测到PC客户端头部，生成临时修复文件：{os.path.basename(tmp_path)}")
        return tmp_path

    def clean_temp(self):
        for fpath in self.temp_files:
            try:
                if os.path.exists(fpath):
                    os.remove(fpath)
            except Exception:
                pass
        self.temp_files.clear()

    def on_close(self):
        self._stop_flag = True
        self.clean_temp()
        self.root.destroy()

    def request_stop(self):
        """请求停止任务"""
        if not self._working:
            return
        self._stop_flag = True
        self.log("\n🛑 用户请求停止任务...")

    def set_ui_busy(self, busy:bool):
        if busy:
            self.btn_start.config(state="disabled")
            self.btn_stop.config(state="normal")
        else:
            self.btn_start.config(state="normal")
            self.btn_stop.config(state="disabled")

    def start_work_thread(self):
        """后台线程执行任务，避免GUI卡死"""
        if self._working:
            return
        t = threading.Thread(target=self.start_work, daemon=True)
        t.start()

    def start_work(self):
        self._working = True
        self._stop_flag = False
        self.root.after(0, lambda:self.set_ui_busy(True))

        try:
            input_root = self.var_input.get().strip()
            output_root = self.var_output.get().strip()
            ffmpeg_exe = self.var_ffmpeg.get().strip()
            resolution = self.var_resolution.get().strip()
            template = self.var_filename_template.get().strip()
            skip_exist = self.var_skip_exists.get()

            if not input_root or not output_root:
                messagebox.showwarning("提示", "请填写输入、输出目录！")
                return
            if not os.path.isdir(input_root):
                messagebox.showerror("错误", "输入目录不存在！")
                return
            if not os.path.isdir(output_root):
                messagebox.showerror("错误", "输出目录不存在！")
                return
            if not os.path.exists(ffmpeg_exe):
                messagebox.showerror("错误", f"找不到ffmpeg: {ffmpeg_exe}")
                return
            if "{index}" not in template:
                messagebox.showerror("模板错误", "文件名模板必须包含 {index} 变量！\n示例：视频_{index}.mp4")
                return

            self.clean_temp()
            self.root.after(0, lambda:self.log_text.delete(1.0, tk.END))
            self.log("🔍 正在递归扫描全部子文件夹，寻找 16/32/64 目录下m4s...")
            file_pairs = self.scan_all_m4s_pairs(input_root)

            if len(file_pairs) == 0:
                messagebox.showinfo("提示", "没有找到任何 video.m4s + audio.m4s 组合！")
                return

            self.log(f"✅ 扫描完成，共找到 {len(file_pairs)} 组音视频")
            idx = 1
            skip_count = 0

            for video_path, audio_path in file_pairs:
                if self._stop_flag:
                    self.log("\n🛑 任务已被用户中止！")
                    break

                self.log(f"\n--- 第{idx}组 ---")
                self.log(f"源video: {video_path}")
                self.log(f"源audio: {audio_path}")

                out_name = template.format(index=idx)
                out_file = os.path.join(output_root, out_name)

                if skip_exist and os.path.exists(out_file):
                    self.log(f"⏭ 文件已存在，跳过：{out_name}")
                    skip_count += 1
                    idx +=1
                    continue

                fix_video = self.fix_m4s_9byte_header(video_path)
                fix_audio = self.fix_m4s_9byte_header(audio_path)

                cmd = [ffmpeg_exe, "-i", fix_video, "-i", fix_audio]
                if resolution:
                    cmd.extend(["-vf", f"scale={resolution}", "-y", out_file])
                else:
                    cmd.extend(["-c", "copy", "-y", out_file])

                self.log(f"输出文件: {out_file}")
                self.log(f"命令: {' '.join(cmd)}")
                ret = subprocess.run(
                    cmd,
                    capture_output=True,
                    encoding="utf-8",
                    errors="ignore",
                    creationflags=subprocess.CREATE_NO_WINDOW
                )
                if ret.returncode == 0:
                    self.log(f"✅ 输出成功")
                else:
                    self.log(f"❌ 失败，返回码={ret.returncode}")
                    self.log(f"stderr:\n{ret.stderr[:800]}")
                idx +=1

            self.log(f"\n========== 任务结束 ==========")
            self.log(f"总任务：{len(file_pairs)}，已跳过：{skip_count}")
            messagebox.showinfo("完成", f"处理完毕\n总任务：{len(file_pairs)}，已跳过：{skip_count}")

        finally:
            self.clean_temp()
            self._working = False
            self.root.after(0, lambda:self.set_ui_busy(False))

    def save_config(self):
        """保存配置json"""
        cfg = {
            "input": self.var_input.get(),
            "output": self.var_output.get(),
            "ffmpeg": self.var_ffmpeg.get(),
            "resolution": self.var_resolution.get(),
            "template": self.var_filename_template.get(),
            "fix_header": self.var_fix_pc_header.get(),
            "skip_exists": self.var_skip_exists.get()
        }
        fp = filedialog.asksaveasfilename(
            title="保存配置",
            defaultextension=".json",
            filetypes=[("配置文件","*.json"),("全部文件","*.*")]
        )
        if not fp:
            return
        try:
            with open(fp,"w",encoding="utf‑8") as f:
                json.dump(cfg,f,ensure_ascii=False,indent=2)
            messagebox.showinfo("成功","配置已保存")
        except Exception as e:
            messagebox.showerror("保存失败",str(e))

    def load_config(self):
        fp = filedialog.askopenfilename(
            title="加载配置",
            filetypes=[("配置文件","*.json"),("全部文件","*.*")]
        )
        if not fp:
            return
        try:
            with open(fp,"r",encoding="utf‑8") as f:
                cfg = json.load(f)
            self.var_input.set(cfg.get("input",""))
            self.var_output.set(cfg.get("output",""))
            self.var_ffmpeg.set(cfg.get("ffmpeg",""))
            self.var_resolution.set(cfg.get("resolution",""))
            self.var_filename_template.set(cfg.get("template","{index}.mp4"))
            self.var_fix_pc_header.set(cfg.get("fix_header",True))
            self.var_skip_exists.set(cfg.get("skip_exists",True))
            messagebox.showinfo("成功","配置已加载")
        except Exception as e:
            messagebox.showerror("加载失败",str(e))

    def export_log(self):
        """导出日志文本"""
        content = self.log_text.get("1.0", tk.END)
        fp = filedialog.asksaveasfilename(
            title="导出日志",
            defaultextension=".txt",
            filetypes=[("文本日志","*.txt"),("全部文件","*.*")]
        )
        if not fp:
            return
        try:
            with open(fp,"w",encoding="utf‑8") as f:
                f.write(content)
            messagebox.showinfo("成功",f"日志已导出至：{fp}")
        except Exception as e:
            messagebox.showerror("导出失败",str(e))


if __name__ == "__main__":
    app = tk.Tk()
    gui = M4SMergeGUI(app)
    app.mainloop()
