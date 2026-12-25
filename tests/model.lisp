;;; Interpret the forms in exits.lisp and multiple-values.lisp. A result is
;;; a list of values or a transfer still on its way out (CLHS 5.2). No two enclosing
;;; blocks or tagbodies here use the same name. Catch tags CAN be the same.
(in-package :grammar)
(defstruct transfer kind target result)
(defvar *globals*) ; proclaimed special, with their initial cells
(defun cell (name env dynamic)
  (let ((local (assoc name env)))
    (if (or (eq (cdr local) :special) (assoc name *globals*))
        (or (assoc name dynamic) (assoc name *globals*) (error "No binding for ~s" name))
        (or local (error "No lexical binding for ~s" name)))))

;; A closure saves ENV, including :SPECIAL markers, but gets DYNAMIC
;; from its caller. Extending either list leaves the caller's list alone.
;; MANY propagates a transfer. A target or cleanup inspects the result itself.
(defun interpret (form env dynamic)
  (labels ((many (x)
             (let ((r (interpret x env dynamic)))
               (if (transfer-p r) (return-from interpret r) r)))
           (one (x) (car (many x)))
           (body (forms)
             (loop with r = '(nil) for x in forms do (setf r (many x)) finally (return r)))
           (receive (kind target forms)
             (let ((r (interpret (cons 'progn forms) env dynamic)))
               (if (and (transfer-p r) (eq (transfer-kind r) kind) (eq (transfer-target r) target))
                   (transfer-result r) r)))
           (bind (names values forms sequential)
             ;; VALUES are initializers for LET*, already evaluated otherwise.
             (let ((specials (when (and (consp (car forms)) (eq (caar forms) 'declare)) (cdadr (pop forms)))))
               (loop for name in names
                     for value = (if sequential (one (pop values)) (pop values))
                     do (if (or (member name specials) (assoc name *globals*))
                            (progn (push (cons name value) dynamic) (push (cons name :special) env))
                            (push (cons name value) env)))
               (body forms)))
           (invoke (fn args)
             (case fn
               (values args)
               (list (list args))
               (t (destructuring-bind (saved names . forms) fn
                    (setf env saved)
                    (bind names args forms nil))))))
    (when (atom form)
      (let ((value (if (variable-p form) (cdr (cell form env dynamic)) form)))
        (when (eq value :unbound) (throw 'failed (format nil "ERROR UNBOUND-VARIABLE ~a" form)))
        (return-from interpret (list value))))
    (destructuring-bind (op . args) form
      (let ((a (first args)) (b (second args)))
        (case op
          (quote (list a))
          (progn (body args))
          (list (list (mapcar #'one args)))
          (cons (list (cons (one a) (one b))))
          (car (list (car (one a))))
          ((defvar defparameter)
           (unless (assoc a *globals*) (push (cons a :unbound) *globals*))
           (let ((slot (assoc a *globals*)))
             (when (and (cdr args) (or (eq op 'defparameter) (eq (cdr slot) :unbound)))
               (setf (cdr slot) (one b))))
           (list a))
          (setq (list (setf (cdr (cell a env dynamic)) (one b))))
          ((let let*)
           (let ((inits (mapcar #'second a)))
             (bind (mapcar #'car a) (if (eq op 'let) (mapcar #'one inits) inits) (cdr args) (eq op 'let*))))
          (progv
           (loop with names = (one a) with values = (one b)
                 for name in names do (push (cons name (if values (pop values) :unbound)) dynamic))
           (body (cddr args)))
          (function (list (if (symbolp a) a (cons env (cdr a)))))
          (values (mapcar #'one args))
          (values-list (one a))
          (multiple-value-list (list (many a)))
          (multiple-value-call (invoke (one a) (loop for x in (cdr args) append (many x))))
          (multiple-value-bind (bind a (many b) (cddr args) nil))
          (multiple-value-setq
           (let ((values (many b)))
             (loop for name in a for i from 0 do (setf (cdr (cell name env dynamic)) (nth i values)))
             (list (car values))))
          (nth-value (list (nth (one a) (many b))))
          (funcall (invoke (one a) (mapcar #'one (cdr args))))
          (flet
           (destructuring-bind ((name . fn)) a
             (push (cons name (cons env fn)) env)
             (body (cdr args))))
          (catch (receive 'throw (one a) (cdr args)))
          (block (receive 'return-from a (cdr args)))
          (throw (make-transfer :kind op :target (one a) :result (many b)))
          (return-from (make-transfer :kind op :target a :result (many b)))
          (go (make-transfer :kind op :target a))
          (tagbody
           (loop while args for x = (pop args)
                 when (consp x)
                   do (let ((r (interpret x env dynamic)))
                        (when (transfer-p r)
                          (unless (and (eq (transfer-kind r) 'go) (member (transfer-target r) args))
                            (return-from interpret r))
                          (setf args (cdr (member (transfer-target r) args))))))
           '(nil))
          (multiple-value-prog1
           (let ((r (many a))) (body (cdr args)) r))
          (unwind-protect
           (let ((r (interpret a env dynamic))) (body (cdr args)) r))
          (t (invoke (or (cdr (assoc op env)) (error "Unknown operator ~s" op)) (mapcar #'one args))))))))

(defun model-case (rule forms kind)
  (let ((*globals* nil) (*print-pretty* nil))
    (assert (every #'form-p forms))
    (values (format nil "~{~s~^~%~}" forms)
            (if (supported-p rule)
                (format nil "~{~a~^~%~}"
                        (loop for form in forms
                              collect (catch 'failed
                                        (let ((r (interpret form nil nil)))
                                          (cond ((not (transfer-p r)) (prin1-to-string (car r)))
                                                ((eq (transfer-kind r) 'throw) "ERROR CONTROL-ERROR")
                                                (t (error "Lost exit ~s" r)))))))
                "refused")
            kind)))

(defun around (rule inside)
  (subst inside 'inside (first (generate rule))))
(defun exit-case ()
  (let* ((rule (assoc 'exits *rules*))
         (mark (pick '(:a :b :c)))
         (other (pick (remove mark '(:a :b :c))))
         (n (random 1000)))
    (flet ((recording (id) `(setq trail (cons (list ,id x (peek)) trail))))
      (destructuring-bind (kind context exit) (first (generate (fifth rule)))
        (let* ((inner `(progn ,(recording 1) (setq x ,(incf n)) (setq *v* ,(incf n))
                              ,(recording 2) ,exit))
               (inside (around 'crossing inner)))
          (loop repeat (1+ (random 3)) for i from 3 by 3
                do (setf inside
                         (sublis `((initial . ,(incf n)) (new . ,(incf n)) (extra . ,(incf n))
                                   (observe . (setq trail (cons y trail))))
                                 (around 'rebinding
                                         `(unwind-protect ,inside ,(recording i) ,(recording (1+ i)))))
                         inside `(unwind-protect ,inside ,(recording (+ i 2)))))
          (model-case
           rule
           `((defvar *v* ,(incf n)) (defvar *v* ,(incf n)) *v* (defparameter *v* ,(incf n)) *v*
             (let ((x ,(incf n)) (trail nil))
               (declare (special x))
               (flet ((peek () (list x *v*)))
                 (let ((x ,(incf n)))
                   (list ,(sublis `((mark . ,mark) (other-mark . ,other) (computed . (car (list ,mark)))
                                    (initial . ,(incf n)) (payload . (list x (peek)))
                                    (missed . ,(recording -1)) (arrived . ,(recording 0)))
                                  (subst inside 'inside context))
                         x (peek) trail))))
             *v*)
           kind))))))

(defun multiple-values-case ()
  (let* ((rule (assoc 'multiple-values *rules*))
         (source (generate 'producer))
         (n (second source))
         (*variables* nil)
         (names (loop repeat (pick '(0 1 2 3 4 20 21)) collect (fresh)))
         (next (random 1000)))
    (flet ((note (i) `(setq trail (cons ,i trail)))
           (produce (op count)
             (let ((items (loop repeat count collect (incf next))))
               (ecase op
                 (values `(values ,@items))
                 (values-list `(values-list (list ,@items)))))))
      (destructuring-bind (kind consumer) (first (generate (fifth rule)))
        (let ((inside `(progn ,(note 0) ,(apply #'produce source))))
          (loop for i from 1 to (1+ (random 4))
                do (setf inside (sublis `((note . ,(note i)) (destination . ,(fresh)))
                                        (around 'passage inside))))
          (let ((result
                  (sublis `((names . ,names) (bindings . ,(loop for v in names collect (list v -1)))
                            (report . (list ,@names)) (inside . ,inside)
                            (index . ,(pick (list 0 (max 0 (1- n)) n (random 21))))
                            (before . (progn ,(note -1) ,(produce 'values (random 4))))
                            (after . (progn ,(note -2) ,(produce 'values-list (random 4)))))
                          consumer)))
            (model-case rule `((let ((trail nil)) (list (multiple-value-list ,result) trail))) kind)))))))
