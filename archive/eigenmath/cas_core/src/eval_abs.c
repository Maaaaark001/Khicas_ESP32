void
eval_abs(struct atom *p1)
{
	push(cadr(p1));
	evalf();
	absfunc();
}

void
absfunc(void)
{
	int i, h, n;
	struct atom *p1, *p2;

	p1 = pop();

	if (istensor(p1)) {
		if (p1->u.tensor->ndim > 1) {
			push_symbol(ABS);
			push(p1);
			list(2);
			return;
		}
		// |v| = sqrt(sum conj(v_i) * v_i)
		//
		// Note: using conj(v_i) * v_i rather than abs(v_i)^2. The two are
		// mathematically identical (conj(z)*z = |z|^2), but abs(v_i)^2 does
		// not reduce, so |(1,2t)| used to come out as
		// sqrt(4 abs(t)^2 + 1) instead of the expected sqrt(1 + 4t^2).
		// The engine already knows conj(x)*x -> x^2 for real symbols, and
		// evaluates conj(z)*z to a number for complex z, so this form
		// simplifies in both cases.
		n = p1->u.tensor->dim[0];
		for (i = 0; i < n; i++) {
			push(p1->u.tensor->elem[i]);
			conjfunc();
			push(p1->u.tensor->elem[i]);
			multiply();
		}
		add_terms(n);
		sqrtfunc();
		return;
	}

	// abs(a * b) -> abs(a) * abs(b)

	if (car(p1) == symbol(MULTIPLY)) {
		h = tos;
		p1 = cdr(p1);
		while (iscons(p1)) {
			push(car(p1));
			absfunc();
			p1 = cdr(p1);
		}
		multiply_factors(tos - h);
		return;
	}

	// abs(-1) -> 1

	if (isnum(p1)) {
		push(p1);
		if (isnegativenumber(p1))
			negate();
		return;
	}

	// abs(sqrt(2)) -> sqrt(2)

	if (isconst(p1)) {
		push(p1);
		floatfunc();
		p2 = pop();
		if (isnum(p2)) {
			push(p1);
			if (isnegativenumber(p2))
				negate();
			return;
		}
	}

	// abs(1 / a) -> 1 / abs(a)

	if (car(p1) == symbol(POWER) && isnegativeterm(caddr(p1))) {
		push(p1);
		reciprocate();
		absfunc();
		reciprocate();
		return;
	}

	// abs(1 + 2 i) -> sqrt(5)

	// abs(exp(i theta)) -> 1

	push(p1);
	push(p1);
	conjfunc();
	multiply();
	p2 = pop();
	if (isnum(p2)) {
		push(p2);
		sqrtfunc();
		return;
	}

	// abs(b - a) -> abs(a - b)

	if (car(p1) == symbol(ADD) && isnegativeterm(cadr(p1))) {
		push(p1);
		negate();
		p1 = pop();
	}

	push_symbol(ABS);
	push(p1);
	list(2);
}
