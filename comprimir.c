/*
 * comprimir.c - Aproximação de imagens em tons de cinza usando SVD.
 * A imagem é tratada como uma matriz A (altura x largura).
 * O método de Jacobi unilateral calcula os valores singulares e reconstrói
 * A_k usando somente os k maiores valores singulares.
 */
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct { int w, h; unsigned char *rgb; } Img;

typedef struct {
    unsigned char *cinza;
    int w, h, k, max_k;
    double erro_relativo;
    double dados_orig, dados_comp;
    double reducao_percentual;
} Resultado;

static void *xmalloc(size_t n)
{
    void *p = malloc(n ? n : 1);
    if (!p) { fprintf(stderr, "Erro: memória insuficiente.\n"); exit(1); }
    return p;
}

static void tam_humano(size_t n, char *out, size_t cap)
{
    if (n < 1024) snprintf(out, cap, "%zu B", n);
    else if (n < 1024 * 1024) snprintf(out, cap, "%.1f KB", n / 1024.0);
    else snprintf(out, cap, "%.2f MB", n / 1048576.0);
}

/* Decompõe A (m x n, m >= n) por Jacobi unilateral.
   B começa como A; ao final, B = U*Sigma e V contém os vetores à direita. */
static int svd_jacobi(double *B, int m, int n, double *V, double *sigma)
{
    for (int i = 0; i < n*n; i++) V[i] = 0.0;
    for (int i = 0; i < n; i++) V[(size_t)i*n+i] = 1.0;

    const double tol = 1e-10;
    int convergiu = 0;
    for (int sweep = 0; sweep < 80; sweep++) {
        int mudou = 0;
        for (int p = 0; p < n-1; p++) {
            for (int q = p+1; q < n; q++) {
                double a = 0.0, b = 0.0, g = 0.0;
                for (int i = 0; i < m; i++) {
                    double x = B[(size_t)i*n+p], y = B[(size_t)i*n+q];
                    a += x*x; b += y*y; g += x*y;
                }
                if (a == 0.0 || b == 0.0 || fabs(g) <= tol*sqrt(a*b)) continue;
                double z = (b-a)/(2.0*g);
                double t = (z >= 0.0 ? 1.0 : -1.0) /
                           (fabs(z) + sqrt(1.0 + z*z));
                double c = 1.0/sqrt(1.0+t*t), s = c*t;
                for (int i = 0; i < m; i++) {
                    size_t ip = (size_t)i*n+p, iq = (size_t)i*n+q;
                    double x = B[ip], y = B[iq];
                    B[ip] = c*x - s*y;
                    B[iq] = s*x + c*y;
                }
                for (int i = 0; i < n; i++) {
                    size_t ip = (size_t)i*n+p, iq = (size_t)i*n+q;
                    double x = V[ip], y = V[iq];
                    V[ip] = c*x - s*y;
                    V[iq] = s*x + c*y;
                }
                mudou = 1;
            }
        }
        if (!mudou) { convergiu = 1; break; }
    }

    for (int j = 0; j < n; j++) {
        double soma = 0.0;
        for (int i = 0; i < m; i++) {
            double x = B[(size_t)i*n+j];
            soma += x*x;
        }
        sigma[j] = sqrt(soma);
    }

    /* Ordena os valores singulares do maior para o menor, junto com B e V. */
    for (int i = 0; i < n-1; i++) {
        int maior = i;
        for (int j = i+1; j < n; j++)
            if (sigma[j] > sigma[maior]) maior = j;
        if (maior != i) {
            double tmp = sigma[i]; sigma[i] = sigma[maior]; sigma[maior] = tmp;
            for (int r = 0; r < m; r++) {
                size_t x=(size_t)r*n+i, y=(size_t)r*n+maior;
                tmp=B[x]; B[x]=B[y]; B[y]=tmp;
            }
            for (int r = 0; r < n; r++) {
                size_t x=(size_t)r*n+i, y=(size_t)r*n+maior;
                tmp=V[x]; V[x]=V[y]; V[y]=tmp;
            }
        }
    }
    return convergiu;
}

/* Acesso à matriz orientada como matriz alta (M x N). */
static double valor_a(const unsigned char *A, int largura, int transposta, int i, int j)
{
    return transposta ? (double)A[(size_t)j*largura+i]
                      : (double)A[(size_t)i*largura+j];
}

static void ortonormalizar(double *Q, int linhas, int colunas)
{
    for (int j=0; j<colunas; j++) {
        /* Duas passagens de Gram-Schmidt melhoram a ortogonalidade numérica. */
        for (int passagem=0; passagem<2; passagem++) {
            for (int p=0; p<j; p++) {
                double dot=0.0;
                for (int i=0; i<linhas; i++)
                    dot += Q[(size_t)i*colunas+p]*Q[(size_t)i*colunas+j];
                for (int i=0; i<linhas; i++)
                    Q[(size_t)i*colunas+j] -= dot*Q[(size_t)i*colunas+p];
            }
        }
        double norma=0.0;
        for (int i=0; i<linhas; i++) {
            double v=Q[(size_t)i*colunas+j]; norma += v*v;
        }
        norma=sqrt(norma);
        if (norma>1e-12)
            for (int i=0; i<linhas; i++) Q[(size_t)i*colunas+j] /= norma;
        else
            for (int i=0; i<linhas; i++) Q[(size_t)i*colunas+j] = 0.0;
    }
}

/* Multiplica A^T por Q: A tem dimensões M x N; Q tem M x L. */
static void multiplicar_at_q(const unsigned char *A, int largura, int transposta,
                             int M, int N, int L, const double *Q, double *Z)
{
    memset(Z,0,(size_t)N*L*sizeof(double));
    for (int i=0; i<M; i++)
        for (int j=0; j<N; j++) {
            double a=valor_a(A,largura,transposta,i,j);
            for (int t=0; t<L; t++)
                Z[(size_t)j*L+t] += a*Q[(size_t)i*L+t];
        }
}

/* Multiplica A por Z: resultado Y tem dimensões M x L. */
static void multiplicar_a_z(const unsigned char *A, int largura, int transposta,
                            int M, int N, int L, const double *Z, double *Y)
{
    memset(Y,0,(size_t)M*L*sizeof(double));
    for (int i=0; i<M; i++)
        for (int j=0; j<N; j++) {
            double a=valor_a(A,largura,transposta,i,j);
            for (int t=0; t<L; t++)
                Y[(size_t)i*L+t] += a*Z[(size_t)j*L+t];
        }
}

/* Recebe RGB, converte para cinza e calcula uma aproximação SVD de posto k.
   A busca aleatorizada reduz o custo quando k é pequeno; a SVD final é feita
   sobre uma matriz menor e usa Jacobi unilateral. */
static int comprimir_mem(const Img *im, int k, Resultado *r)
{
    if (!im || !im->rgb || im->w<=0 || im->h<=0) return 0;
    int m=im->h, n=im->w, transposta=(m<n);
    int M=transposta?n:m, N=transposta?m:n;
    size_t total=(size_t)m*n;
    if (N<=0 || total>SIZE_MAX/sizeof(double)) return 0;

    unsigned char *original=(unsigned char*)xmalloc(total);
    for (size_t i=0;i<total;i++) {
        double R=im->rgb[i*3], G=im->rgb[i*3+1], Bc=im->rgb[i*3+2];
        original[i]=(unsigned char)(0.299*R+0.587*G+0.114*Bc+0.5);
    }

    int maxk=N;
    if (k<1) k=1;
    if (k>maxk) k=maxk;
    if (k==maxk) {
        unsigned char *saida=(unsigned char*)xmalloc(total);
        memcpy(saida,original,total);
        double bruto=(double)m*n, estimado=(double)k*(m+n+1);
        r->cinza=saida; r->w=n; r->h=m; r->k=k; r->max_k=maxk;
        r->erro_relativo=0.0;
        r->dados_orig=bruto; r->dados_comp=estimado;
        r->reducao_percentual=bruto>0?100.0*(1.0-estimado/bruto):0.0;
        free(original);
        return 1;
    }
    int L=k+8;
    if (L>N) L=N;

    double *Q=(double*)xmalloc((size_t)M*L*sizeof(double));
    double *Z=(double*)xmalloc((size_t)N*L*sizeof(double));
    double *Y=(double*)xmalloc((size_t)M*L*sizeof(double));
    double *V=(double*)xmalloc((size_t)L*L*sizeof(double));
    double *sigma=(double*)xmalloc((size_t)L*sizeof(double));

    /* Matriz aleatória determinística Omega (N x L). */
    uint32_t estado=0x6D2B79F5u;
    for (int i=0;i<M;i++) for (int t=0;t<L;t++) {
        estado ^= estado<<13; estado ^= estado>>17; estado ^= estado<<5;
        Q[(size_t)i*L+t]=((double)(estado & 0xFFFFu)/32767.5)-1.0;
    }

    /* Q aproxima o espaço das colunas de A. Duas iterações de potência
       ajudam a capturar direções associadas aos maiores valores singulares. */
    multiplicar_a_z(original,n,transposta,M,N,L,Q,Y);
    memcpy(Q,Y,(size_t)M*L*sizeof(double));
    ortonormalizar(Q,M,L);
    for (int it=0;it<2;it++) {
        multiplicar_at_q(original,n,transposta,M,N,L,Q,Z);
        multiplicar_a_z(original,n,transposta,M,N,L,Z,Y);
        memcpy(Q,Y,(size_t)M*L*sizeof(double));
        ortonormalizar(Q,M,L);
    }

    /* Z = A^T Q. Sua SVD fornece a base direita e os valores singulares. */
    multiplicar_at_q(original,n,transposta,M,N,L,Q,Z);
    if (!svd_jacobi(Z,N,L,V,sigma)) {
        free(original); free(Q); free(Z); free(Y); free(V); free(sigma);
        return 0;
    }

    /* QV = Q * V. A_k = (Q V)_k * (A^T Q V)_k^T. */
    double *QV=(double*)xmalloc((size_t)M*L*sizeof(double));
    for (int i=0;i<M;i++) for (int t=0;t<L;t++) {
        double soma=0.0;
        for (int j=0;j<L;j++)
            soma += Q[(size_t)i*L+j]*V[(size_t)j*L+t];
        QV[(size_t)i*L+t]=soma;
    }

    unsigned char *saida=(unsigned char*)xmalloc(total);
    double erro2=0.0,norma2=0.0;
    for (int y=0;y<m;y++) for (int x=0;x<n;x++) {
        int i=transposta?x:y, j=transposta?y:x;
        double valor=0.0;
        for (int t=0;t<k;t++)
            valor += QV[(size_t)i*L+t]*Z[(size_t)j*L+t];

        /* O erro de Frobenius é medido na aproximação matemática,
           antes de limitar/arredondar os pixels para gravar a imagem. */
        double dif=(double)original[(size_t)y*n+x]-valor;
        erro2+=dif*dif;
        norma2+=(double)original[(size_t)y*n+x]*original[(size_t)y*n+x];

        if (valor<0) valor=0;
        if (valor>255) valor=255;
        unsigned char px=(unsigned char)(valor+0.5);
        saida[(size_t)y*n+x]=px;
    }

    double bruto=(double)m*n, estimado=(double)k*(m+n+1);
    r->cinza=saida; r->w=n; r->h=m; r->k=k; r->max_k=maxk;
    r->erro_relativo=norma2>0?sqrt(erro2/norma2):sqrt(erro2);
    r->dados_orig=bruto; r->dados_comp=estimado;
    r->reducao_percentual=bruto>0?100.0*(1.0-estimado/bruto):0.0;

    free(original); free(Q); free(Z); free(Y); free(V); free(sigma); free(QV);
    return 1;
}
