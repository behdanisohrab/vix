(def git-count 0)
(def git-threshold 30)

(def git-update
  (fn (event path)
    (def p (if path path (editor-buffer-path)))
    (if (= p "")
      (editor-set-git-status "")
      (do
        (def s (git-status p))
        (if (= s "")
          (editor-set-git-status "")
          (editor-set-git-status s))))))

(def git-on-key
  (fn (event key)
    (def git-count (+ git-count 1))
    (if (> git-count git-threshold)
      (do
        (def git-count 0)
        (git-update "KEY" (editor-buffer-path))))))

(def git-plugin
  (fn ()
    (plugin-register-hook "on_open" git-update)
    (plugin-register-hook "on_write_post" git-update)
    (plugin-register-hook "on_key" git-on-key)
    (events-subscribe "INIT" git-update)))

(plugin-register "git" git-plugin)
