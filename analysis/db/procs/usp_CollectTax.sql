-- ===========================================================
-- Title		:	usp_CollectTax
-- Author		:	Á¤½Ã¿µ / Seeyoung Jeong (sonador@ncsoft.com)
-- Create date	:	2013-06-13
-- Description	:	¼¼±Ý Â¡¼ö
-- ===========================================================
CREATE PROCEDURE dbo.usp_CollectTax
(
	@Price				BIGINT,
	@UnitPrice			BIGINT,
	@GrossIncome		BIGINT,
	@ResultMoneyAmount	BIGINT	OUTPUT,
	@SaleIncomeTax		BIGINT	OUTPUT,
	@GrossIncomeTax		BIGINT	OUTPUT
)
AS
BEGIN
	SET NOCOUNT, XACT_ABORT ON;
	
	SELECT	@ResultMoneyAmount	= 0,
			@SaleIncomeTax		= 0,
			@GrossIncomeTax		= 0;
	
	DECLARE	@INIT_TRANCOUNT		INT	= @@TRANCOUNT,
			-- Error Code
			@ERR_SUCCESS		INT = 0,
			@ERR_FAILURE		INT = 1;
			
	BEGIN TRY
		-- Transaction validity check
		IF	(@@NESTLEVEL = 1 AND @INIT_TRANCOUNT > 0)
			RAISERROR(N'invalid initial transaction, init trancount:%d', 16, @ERR_FAILURE, @INIT_TRANCOUNT);
		
		IF	(	(ISNULL(@Price, -1) <= 0)
				OR	(ISNULL(@UnitPrice, -1) <= 0)
				OR	(ISNULL(@GrossIncome, -1) < 0)	)
			RAISERROR(N'invalid parameter, price:%I64d, unitPrice:%I64d, grossIncome:%I64d', 16, @ERR_FAILURE, @Price, @UnitPrice, @GrossIncome);
		
		BEGIN
			DECLARE	@saleIncomeTaxRate	INT = 0,
					@grossIncomeTaxRate	INT = 0;
			
			SELECT	TOP(1)
					@saleIncomeTaxRate = TaxRate
			FROM	dbo.SaleIncomeTaxRate
			WHERE	Interval <= @UnitPrice
			ORDER BY Interval DESC;
			
			SELECT	TOP(1)
					@grossIncomeTaxRate = TaxRate
			FROM	dbo.GrossIncomeTaxRate
			WHERE	Interval <= @GrossIncome
			ORDER BY Interval DESC;
			
			SELECT	@SaleIncomeTax		= @Price * @saleIncomeTaxRate / 100,
					@GrossIncomeTax		= @Price * @grossIncomeTaxRate / 100;
			SET		@ResultMoneyAmount	= @Price - (@SaleIncomeTax + @GrossIncomeTax);
			
			IF	(@ResultMoneyAmount > @Price OR @ResultMoneyAmount <= 0)
				RAISERROR(N'invalid result money amount, price:%I64d, saleIncomeTax:%I64d, saleIncomeTaxRate:%d, grossIncomeTax:%I64d, grossIncomeTaxRate:%d', 16, @ERR_FAILURE,
														@Price, @SaleIncomeTax, @saleIncomeTaxRate, @GrossIncomeTax, @grossIncomeTaxRate);
		END
		
		RETURN	@ERR_SUCCESS;
	END TRY
	BEGIN CATCH
		IF	(XACT_STATE() != 0 AND @INIT_TRANCOUNT = 0)	BEGIN
			ROLLBACK;
			EXEC dbo.usp_LogError;
		END
		
		DECLARE	@ERR_NUMBER		INT				= ERROR_NUMBER(),
				@ERR_SEVERITY	INT				= ERROR_SEVERITY(),
				@ERR_STATE		INT				= ERROR_STATE(),
				@ERR_PROCEDURE	NVARCHAR(126)	= ERROR_PROCEDURE(),
				@ERR_MESSAGE	NVARCHAR(2048)	= ERROR_MESSAGE(),
				@ERR_CODE		INT				= @ERR_FAILURE;
		
		IF	(@ERR_NUMBER >= 50000)	BEGIN
			IF	(@ERR_PROCEDURE = OBJECT_NAME(@@PROCID))
				SET	@ERR_CODE = @ERR_STATE;
		END
		
		IF	(@@NESTLEVEL = 1)
			RAISERROR(N'[%s], %s', @ERR_SEVERITY, @ERR_CODE, @ERR_PROCEDURE, @ERR_MESSAGE);
		ELSE
			RAISERROR(@ERR_MESSAGE, @ERR_SEVERITY, @ERR_CODE);
		
		RETURN	@ERR_CODE;
	END CATCH
END
