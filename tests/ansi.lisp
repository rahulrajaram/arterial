;;; Loads the ANSI test suite, runs each test on arterial and reports the counts. Run by tests/ansi.sh.
;;; A test becomes a program: the suite's own definitions that it mentions, directly or not, and then its form.
(defpackage :runner (:use :cl) (:shadow #:load))
(in-package :runner)
(defvar *arterial* (first (last sb-ext:*posix-argv* 4)))
(defvar *suite* (first (last sb-ext:*posix-argv* 3)))
(defvar *work* (first (last sb-ext:*posix-argv* 2)))
(defvar *results* (first (last sb-ext:*posix-argv*)))

;;; Loading. Every top-level form is evaluated, and those that define a name are kept.
(defvar *definitions* (make-hash-table)) ; name -> the forms that define it, latest first, as (order . form)
(defvar *order* 0)
(defvar *broken* '())
(defun note (form)
  (when (and (consp form) (symbolp (car form)))
    (cond ((member (car form) '(progn eval-when)) (mapc #'note (cdr form)))
          ((and (eql (search "DEF" (symbol-name (car form))) 0) (consp (cdr form))
                (not (string= (car form) "DEFTEST")) (not (string= (car form) "DEFPACKAGE"))
                ;; The next function notes structures.
                (not (member (symbol-name (car form)) '("DEFSTRUCT" "DEFSTRUCT*" "DEFSTRUCT-WITH-TESTS") :test #'string=))
                ;; The suite wraps two standard macros under their own names; programs use the standard ones.
                (not (member (princ-to-string (second form)) '("HANDLER-CASE" "HANDLER-BIND") :test #'string=)))
           (let ((name (if (consp (second form)) (car (last (second form))) (second form))))
             (when (consp (second form)) ; (setf name), or (name option...) for a structure
               (setf name (if (eq (car (second form)) 'setf) (second (second form)) (car (second form)))))
             (when (and name (symbolp name)
                        ;; The suite's framework, and standard names, which other DEF... forms only mention.
                        (not (member (symbol-package name) (list (find-package :rt) (find-package :cl)))))
               (let ((known (gethash name *definitions*)) (entry (cons (incf *order*) form)))
                 ;; A later function or variable replaces an earlier one; methods and the like add up.
                 (setf (gethash name *definitions*)
                       (if (member (car form) '(defun defmacro defvar defparameter defconstant))
                           (list entry) (cons entry known))))))))))
(defun note-structure (form)
  "Notes a DEFSTRUCT that a macro of the suite made, under the name of each function the suite calls it by."
  (let ((name (if (consp (second form)) (car (second form)) (second form))) (entry (cons (incf *order*) form)) (names '()))
    (labels ((add (x) (when (and x (symbolp x)) (pushnew x names)))
             (suffixed (prefix) (find-symbol (concatenate 'string prefix (symbol-name name)) *package*)))
      (add name) (add (suffixed "MAKE-")) (add (suffixed "COPY-"))
      (add (find-symbol (concatenate 'string (symbol-name name) "-P") *package*))
      (when (consp (second form))
        (dolist (option (cdr (second form)))
          (when (and (consp option) (member (car option) '(:constructor :copier :predicate))) (add (second option))))))
    (dolist (n names) (push entry (gethash n *definitions*)))))
(defun load (file &rest options)
  (declare (ignore options))
  (let* ((path (merge-pathnames file)) (*load-pathname* path) (*load-truename* (truename path))
         (*package* *package*) (*readtable* *readtable*))
    (with-open-file (in path :external-format :utf-8)
      (loop for form = (read in nil in) until (eq form in)
            do (note form)
               (handler-case (handler-bind ((warning #'muffle-warning)) (eval form))
                 (error (e) (push (list (file-namestring path) form e) *broken*)))
               (cond ((atom form))
                     ((and (symbolp (car form)) (member (symbol-name (car form)) '("DEFSTRUCT" "DEFSTRUCT*") :test #'string=))
                      (note-structure (cons 'defstruct (cdr form))))
                     ((and (symbolp (car form)) (string= (car form) "DEFSTRUCT-WITH-TESTS"))
                      (note-structure (cons 'defstruct (cdr form))))))))
  t)
(defun load-suite ()
  (let ((*default-pathname-defaults* (pathname *suite*)) (*package* (find-package :cl-user))
        (*standard-output* (make-broadcast-stream)) (*error-output* (make-broadcast-stream)))
    (set (intern "*EXTRINSIC-SYMBOLS*" :cl-user) '(load)) ; so that the suite calls this LOAD
    (let ((plain (intern "COMPILE-AND-LOAD" :cl-user)) (auxiliary (intern "COMPILE-AND-LOAD*" :cl-user)))
      (setf (fdefinition plain) (lambda (file &rest options) (declare (ignore options)) (load file))
            (fdefinition auxiliary)
            (lambda (file &rest options)
              (declare (ignore options)) (load (merge-pathnames file (concatenate 'string *suite* "auxiliary/"))))))
    (load "rt-package.lsp") (load "rt.lsp") (load "cl-test-package.lsp")
    (setf *package* (find-package :cl-test))
    (dolist (file '("ansi-aux-macros.lsp" "random-aux.lsp" "ansi-aux.lsp"))
      (when (string= file "random-aux.lsp") (load "universe.lsp"))
      (load (concatenate 'string "auxiliary/" file)))
    (load "cl-symbol-names.lsp") (load "notes.lsp")
    ;; gclload2.lsp only names the directories to load.
    (load "gclload2.lsp")))

;;; Writing programs.
(defun map-symbols (f x &optional operator)
  "Calls F on each symbol in X, and whether it stands where a function's name can: first in a list, or in #' or a quote."
  (loop (cond ((sb-impl::comma-p x) (setf x (sb-impl::comma-expr x)))
              ((atom x) (when (and x (symbolp x)) (funcall f x operator)) (return))
              ((and (member (car x) '(function quote)) (consp (cdr x)) (symbolp (second x)))
               (map-symbols f (second x) t) (return))
              (t (map-symbols f (pop x) t)
                 (loop while (consp x) do (map-symbols f (pop x)))))))
(defun circular-p (x &aux (budget 200000))
  (labels ((walk (x) (loop while (consp x) do (when (minusp (decf budget)) (return-from circular-p t)) (walk (pop x)))))
    (walk x) nil))
(defun names-one-symbol-twice-p (x &aux (seen '()))
  "True if a symbol without a package stands in X more than once. Without labels it would be read as several."
  (labels ((walk (x)
             (cond ((sb-impl::comma-p x) (walk (sb-impl::comma-expr x)))
                   ((consp x) (loop while (consp x) do (walk (pop x))) (when x (walk x)))
                   ((and x (symbolp x) (null (symbol-package x)))
                    (when (member x seen) (return-from names-one-symbol-twice-p t))
                    (push x seen)))))
    (walk x) nil))
(defun needed (form)
  "The definitions FORM depends on, in the order the suite makes them."
  (let ((seen (make-hash-table)) (found '()))
    (labels ((visit (x) (unless (circular-p x) (map-symbols #'look x)))
             (look (s operator)
               (loop for entry in (gethash s *definitions*)
                     unless (or (gethash entry seen)
                                (and (not operator) (member (cadr entry) '(defun defmacro defgeneric defmethod))))
                       do (setf (gethash entry seen) t) (push entry found) (visit (cdr entry)))))
      (visit form))
    (mapcar #'cdr (sort found #'< :key #'car))))
(defun packages-of (forms &aux (found '()))
  "A DEFPACKAGE for each package that the suite made and that the symbols of FORMS belong to."
  (unless (circular-p forms)
    (map-symbols (lambda (s operator)
                   (declare (ignore operator))
                   (let ((p (symbol-package s)))
                     (when (and p (not (sb-ext:package-locked-p p))
                                (not (member (package-name p) '("CL-TEST" "KEYWORD" "COMMON-LISP" "COMMON-LISP-USER") :test #'string=)))
                       (pushnew (package-name p) found :test #'string=))))
                 forms))
  (loop for name in found
        collect `(defpackage ,name (:use)
                   (:export ,@(sort (loop for s being the external-symbols of name collect (symbol-name s)) #'string<)))))
(defmacro with-suite-syntax (&body body)
  `(with-standard-io-syntax
     (let ((*package* (find-package :cl-test)) (*print-readably* nil) (*print-pretty* t) (*print-right-margin* 100000))
       ,@body)))
(defun write-program (id form definitions)
  "Writes the program. True if no other Lisp can read it: it holds an object without a printed form, or a name of SBCL's own."
  (let ((text (with-output-to-string (out)
                (with-suite-syntax
                  (dolist (x (append definitions (list form)))
                    (let ((*print-circle* (or (circular-p x) (names-one-symbol-twice-p x)))) (prin1 x out) (terpri out)))))))
    (with-open-file (out (format nil "~a/~d.lisp" *work* id) :direction :output :external-format :utf-8) (write-string text out))
    (or (search "#<" text) (search "SB-" text))))

;;; The suite's helpers for tests of errors need COMPILE or EVAL, and WITH-STANDARD-IO-SYNTAX. These ask the same questions
;;; of the condition, except whether it can be printed readably; and the test's own form is compiled where it stands.
(defvar *helpers* '("(defun printable-p (x) (if (stringp (prin1-to-string x)) t nil))"
 "(defmacro signals-error (form error-name &key safety (name nil name-p) inline)
    `(handler-case (progn ,form nil)
       (,error-name (c)
         ,(cond ((eq error-name 'type-error) '(if (typep (type-error-datum c) (type-error-expected-type c)) nil (printable-p c)))
                ((and name-p (or (eq error-name 'undefined-function) (eq error-name 'unbound-variable)))
                 `(if (eq (cell-error-name c) ',name) (printable-p c) nil))
                (t '(printable-p c))))))"
 "(defmacro signals-type-error (var datum-form form &key safety inline)
    `(let ((,var ,datum-form))
       (handler-case (progn ,form nil)
         (type-error (c)
           (cond ((not (eql ,var (type-error-datum c))) (list :datum-mismatch ,var (type-error-datum c)))
                 ((typep (type-error-datum c) (type-error-expected-type c)) :is-typep)
                 (t (printable-p c)))))))"))
(defun use-helpers ()
  (let ((*package* (find-package :cl-test)))
    (dolist (text *helpers*)
      (let ((form (read-from-string text))) (setf (gethash (second form) *definitions*) (list (cons 0 form)))))))

;;; These ask for a package or a symbol that only other tests of the suite make.
(defvar *not-alone* '("FIND-SYMBOL.9" "FIND-SYMBOL.10" "FIND-SYMBOL.11" "FIND-SYMBOL.15" "FIND-SYMBOL.16"))

;;; Judging. OUTPUT holds a line for each definition and one for the test itself.
(defun one-value (form values)
  "FORM, or one whose only value is the list of its values if the test expects none or several, as only the first is printed."
  (if (= (length values) 1) form `(multiple-value-list ,form)))
(defun matches (line values)
  (let ((expected (if (= (length values) 1) (first values) values)))
    (handler-case (with-suite-syntax
                    (multiple-value-bind (x end) (read-from-string line)
                      (and (= end (length line)) (funcall (find-symbol "EQUALP-WITH-CASE" :rt) x expected))))
      (error () nil))))
(defun starts-with (prefix line) (and line (eql (mismatch prefix line) (length prefix))))
(defun judge (status output definitions values unreadable)
  "The verdict, and the line that explains it."
  ;; A string in the result of the test itself may hold line breaks.
  (let* ((own (or (nthcdr definitions output) (last output)))
         (line (format nil "~{~a~^~%~}" own)))
    (cond ((= status 3) (values :refused line))
          ;; 1 if a line reports an error, else 0.
          ((/= status (if (some (lambda (l) (starts-with "ERROR " l)) output) 1 0)) (values :crashed (format nil "status ~d ~a" status (or (car output) ""))))
          ((and unreadable (equal (car (last output)) "ERROR READER-ERROR")) (values :unrunnable "the program cannot be written as text"))
          ((< (length output) (1+ definitions)) (values :fail (format nil "~d lines of output" (length output))))
          ;; The program lacks something the suite made in a way this file didn't notice.
          ((or (starts-with "ERROR UNDEFINED-FUNCTION" line) (starts-with "ERROR UNBOUND-VARIABLE" line))
           (values (if (with-suite-syntax
                         (let ((s (ignore-errors (read-from-string (subseq line (1+ (position #\Space line :from-end t)))))))
                           (and s (symbolp s) (or (fboundp s) (boundp s)))))
                       :unrunnable :fail)
                   line))
          ((matches line values) :pass)
          (t (values :fail line)))))
(defun run-programs (*work*)
  "Runs every program and returns a table from its number to (status . output lines)."
  (sb-ext:run-program "/bin/bash"
    ;; Two processes for each test and no more, because there are 22,000. HEAD ends a program that prints without end;
    ;; the tests after it then have no result, which stops the report. Standard error is kept apart: its first line says why
    ;; a program was refused, and the reports of errors are no part of the answers.
    (list "-c" "run() { for p; do p2=${p##*/}; echo \"=== ${p2%.lisp}\"; timeout 10 \"$0\" --print-values \"$p\" 2>\"$p.err\"; s=$?; why=
                  [ $s -le 1 ] || read -r why <\"$p.err\"; why=${why#*refused: }; why=${why#*reader: }
                  printf '\\n=== end %s %s\\n' $s \"$why\"; done; }
                export -f run
                find \"$1\" -name '*.lisp' -print0 | xargs -0 -P 2 -n 40 bash -c 'run \"$@\" | head -c 50000000 >\"$1.out\"' \"$0\""
          (concatenate 'string *arterial* "/arterial") *work*)
    :output nil :error *error-output*)
  (let ((table (make-hash-table)) (id nil))
    (dolist (file (directory (concatenate 'string *work* "/*.out")) table)
      (with-open-file (in file :external-format :latin-1)
        ;; Each result: === ID, the output, a line break and === end STATUS.
        (loop with lines for line = (read-line in nil) while line
              do (cond ((starts-with "=== end " line)
                        ;; The added line break makes an empty line when the output already ended in one.
                        (when (equal (car lines) "") (pop lines))
                        (multiple-value-bind (status end) (parse-integer line :start 8 :junk-allowed t)
                          (when (< (1+ end) (length line)) (push (subseq line (1+ end)) lines))
                          (setf (gethash id table) (cons status (or (nreverse lines) (list ""))))))
                       ((starts-with "=== " line) (setf id (parse-integer line :start 4) lines '()))
                       (t (push line lines))))))))

(defun report (verdicts)
  "VERDICTS: a list of (verdict name line)."
  (with-open-file (out *results* :direction :output :if-exists :supersede)
    (loop for (verdict name line) in verdicts do (format out "~(~a~)~c~a~c~a~%" verdict #\Tab name #\Tab (or line ""))))
  (flet ((those (verdict) (remove verdict verdicts :key #'car :test-not #'eq)))
    (dolist (verdict '(:crashed :fail))
      (loop for (nil name line) in (those verdict) repeat 20 do (format t "~a ~a: ~a~%" verdict name line)))
    (let ((reasons (make-hash-table :test 'equal)))
      (dolist (v (those :refused)) (incf (gethash (third v) reasons 0)))
      (format t "most common refusals:~%")
      (loop for (reason . n) in (sort (loop for r being the hash-keys of reasons using (hash-value n) collect (cons r n))
                                      #'> :key #'cdr)
            repeat 12 do (format t "~7d ~a~%" n reason)))
    (format t "ansi:~{ ~d ~(~a~),~} of ~d; ~d forms of the suite did not load~%"
            (loop for verdict in '(:pass :fail :refused :crashed :unrunnable) collect (length (those verdict)) collect verdict)
            (length verdicts) (length *broken*))
    (with-open-file (out (format nil "~a/done" *work*) :direction :output) (write-line "done" out))
    (if (or (those :fail) (those :crashed)) 1 0)))

;;; Several processes, because one takes 20 s to write the programs alone. Each does every Nth test from start to end.
(defun verdicts (entries)
  "Writes and runs the programs of ENTRIES, a list of (id . entry), and returns their (id verdict name line)."
  (flet ((get-it (slot entry) (funcall (find-symbol slot :rt) entry)))
    (let* ((tests (loop for (id . entry) in entries
                        collect (let* ((own (needed (get-it "FORM" entry)))
                                       (definitions (append (packages-of (cons (get-it "FORM" entry) own)) own)))
                                  (list id (get-it "NAME" entry) (length definitions) (get-it "VALS" entry)
                                        (write-program id (one-value (get-it "FORM" entry) (get-it "VALS" entry)) definitions)))))
           (results (run-programs *work*)))
      (loop for (id name definitions values unreadable) in tests
            collect (destructuring-bind (status . output) (or (gethash id results) (error "no result for ~a" name))
                      (multiple-value-bind (verdict line) (judge status output definitions values unreadable)
                        (when (and (eq verdict :fail) (member (princ-to-string name) *not-alone* :test #'string=)) (setf verdict :unrunnable))
                        ;; As text, so that the parent needs no package to read it.
                        (list id verdict (princ-to-string name) (substitute #\Space #\Newline (or line "")))))))))
(defun share (entries n of)
  "Runs in a process of its own: the verdicts on every OFth entry from N on, written to a file."
  (setf *work* (format nil "~a/~d" *work* n))
  (ensure-directories-exist (concatenate 'string *work* "/"))
  (let ((mine (verdicts (loop for e in entries for i from 0 when (= (mod i of) n) collect e))))
    (with-open-file (out (concatenate 'string *work* "/verdicts") :direction :output :external-format :utf-8)
      (with-standard-io-syntax (prin1 mine out)))))

(load-suite)
(use-helpers)
(require :sb-posix)
(let* ((entries (loop for entry in (cdr (symbol-value (find-symbol "*ENTRIES*" :rt))) for id from 1 collect (cons id entry)))
       (processes 12)
       (children (loop for n below processes
                       collect (let ((pid (sb-posix:fork)))
                                 (when (zerop pid)
                                   (handler-case (progn (share entries n processes) (sb-ext:exit :code 0 :abort t))
                                     (error (e) (format *error-output* "~a~%" e) (finish-output *error-output*)
                                       (sb-ext:exit :code 1 :abort t))))
                                 pid))))
  (when (null entries) (error "the suite defined no tests: ~s" *broken*))
  (dolist (pid children)
    (unless (eql (nth-value 1 (sb-posix:waitpid pid 0)) 0) (error "a process that runs tests failed")))
  (let ((all (sort (loop for n below processes
                         append (with-open-file (in (format nil "~a/~d/verdicts" *work* n) :external-format :utf-8)
                                  (with-standard-io-syntax (read in))))
                   #'< :key #'car)))
    (unless (equal (mapcar #'car all) (mapcar #'car entries)) (error "some tests have no verdict"))
    (sb-ext:exit :code (report (mapcar #'cdr all)))))
